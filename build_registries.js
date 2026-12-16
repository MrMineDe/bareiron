const fs = require("fs/promises");
const path = require("path");

// --- existing block/item helpers (unchanged) ---

const blockToItemOverrides = {
  "grass_block": "dirt", "snowy_grass_block": "dirt", "stone": "cobblestone",
  "diamond_ore": "diamond", "gold_ore": "raw_gold", "redstone_ore": "redstone",
  "iron_ore": "raw_iron", "coal_ore": "coal", "copper_ore": "raw_copper",
  "snow": "snowball", "dead_bush": "stick"
};
const blockBlacklist = [
  "spruce_", "birch_", "jungle_", "acacia_", "dark_oak_", "mangrove_",
  "cherry_", "pale_oak_", "crimson_", "warped_", "bamboo_", "deepslate",
  "infested_", "stained_", "_terracotta", "_head"
];
const blockWhitelist = [
  "air", "water", "water_1", "water_2", "water_3", "water_4", "water_5",
  "water_6", "water_7", "lava", "lava_2", "lava_4", "lava_6",
  "snowy_grass_block", "mud", "moss_carpet", "oak_slab", "stone_slab",
  "cobblestone_slab", "composter", "coal_block", "copper_ore", "copper_block"
];
const biomes = ["plains", "mangrove_swamp", "desert", "snowy_plains", "beach"];

// --- NBT constants ---

const TAG_END = 0;
const TAG_BYTE = 1;
const TAG_SHORT = 2;
const TAG_INT = 3;
const TAG_LONG = 4;
const TAG_FLOAT = 5;
const TAG_DOUBLE = 6;
const TAG_BYTE_ARRAY = 7;
const TAG_STRING = 8;
const TAG_LIST = 9;
const TAG_COMPOUND = 10;
const TAG_INT_ARRAY = 11;
const TAG_LONG_ARRAY = 12;

// Numeric type hints. Whole numbers default to TAG_Int, fractional to
// TAG_Double. Vanilla's NbtOps coerces numbers liberally (int→float, etc.),
// so most fields work either way, but a few explicit hints make the payload
// match vanilla byte-for-byte.
const numericHints = {
  "damage_type": { "exhaustion": "float" },
  "dimension_type": {
    "coordinate_scale": "double",
    "ambient_light": "float",
    "fixed_time": "long"
  },
  "worldgen/biome": {
    "temperature": "float",
    "downfall": "float"
  },
  "trim_material": { "item_model_index": "float" }
};

function getNumericHint(registryName, keyPath) {
  if (keyPath.length !== 1) return null;
  const key = keyPath[0];
  if (typeof key !== "string") return null;
  const hints = numericHints[registryName];
  return hints ? (hints[key] || null) : null;
}

// Recursively convert a JSON value to an NBT payload.
// Returns { type, payload } (payload excludes the type byte).
function valueToNBT(value, registryName, keyPath) {
  if (value === null || value === undefined) return null;

  if (typeof value === "string") {
    const b = Buffer.from(value, "utf8");
    const payload = Buffer.alloc(2 + b.length);
    payload.writeUInt16BE(b.length, 0);
    b.copy(payload, 2);
    return { type: TAG_STRING, payload };
  }

  if (typeof value === "boolean") {
    return { type: TAG_BYTE, payload: Buffer.from([value ? 1 : 0]) };
  }

  if (typeof value === "number") {
    const hint = getNumericHint(registryName, keyPath);
    if (hint === "float") {
      const buf = Buffer.alloc(4); buf.writeFloatBE(value, 0);
      return { type: TAG_FLOAT, payload: buf };
    }
    if (hint === "double") {
      const buf = Buffer.alloc(8); buf.writeDoubleBE(value, 0);
      return { type: TAG_DOUBLE, payload: buf };
    }
    if (hint === "long") {
      const buf = Buffer.alloc(8); buf.writeBigInt64BE(BigInt(Math.trunc(value)), 0);
      return { type: TAG_LONG, payload: buf };
    }
    if (Number.isInteger(value)) {
      const buf = Buffer.alloc(4); buf.writeInt32BE(value, 0);
      return { type: TAG_INT, payload: buf };
    }
    const buf = Buffer.alloc(8); buf.writeDoubleBE(value, 0);
    return { type: TAG_DOUBLE, payload: buf };
  }

  if (Array.isArray(value)) {
    if (value.length === 0) {
      const buf = Buffer.alloc(5);
      buf.writeUInt8(TAG_END, 0);
      buf.writeInt32BE(0, 1);
      return { type: TAG_LIST, payload: buf };
    }
    const elements = value.map((v, i) => valueToNBT(v, registryName, [...keyPath, i]));
    const nonNull = elements.filter(e => e !== null);
    if (nonNull.length === 0) {
      const buf = Buffer.alloc(5);
      buf.writeUInt8(TAG_END, 0);
      buf.writeInt32BE(0, 1);
      return { type: TAG_LIST, payload: buf };
    }
    const elementType = nonNull[0].type;
    for (const el of nonNull) {
      if (el.type !== elementType) {
        throw new Error(`Mixed NBT types in list at ${registryName}/${keyPath.join('.')}: ${elementType} vs ${el.type}`);
      }
    }
    const header = Buffer.alloc(5);
    header.writeUInt8(elementType, 0);
    header.writeInt32BE(value.length, 1);
    const parts = [header];
    for (const el of elements) {
      if (el === null) {
        // Should not happen for Minecraft data, but pad with a zero value
        if (elementType === TAG_COMPOUND || elementType === TAG_LIST) parts.push(Buffer.from([TAG_END]));
        else if (elementType === TAG_STRING) parts.push(Buffer.alloc(2));
        else if (elementType === TAG_INT || elementType === TAG_FLOAT) parts.push(Buffer.alloc(4));
        else if (elementType === TAG_LONG || elementType === TAG_DOUBLE) parts.push(Buffer.alloc(8));
        else if (elementType === TAG_BYTE) parts.push(Buffer.from([0]));
        else if (elementType === TAG_SHORT) parts.push(Buffer.alloc(2));
        else throw new Error(`Cannot pad list element of type ${elementType}`);
      } else {
        parts.push(el.payload);
      }
    }
    return { type: TAG_LIST, payload: Buffer.concat(parts) };
  }

  if (typeof value === "object") {
    const parts = [];
    for (const [k, v] of Object.entries(value)) {
      const child = valueToNBT(v, registryName, [...keyPath, k]);
      if (child === null) continue;
      const nameBuf = Buffer.from(k, "utf8");
      const nameLenBuf = Buffer.alloc(2);
      nameLenBuf.writeUInt16BE(nameBuf.length, 0);
      parts.push(nameLenBuf, nameBuf);
      parts.push(Buffer.from([child.type]));
      parts.push(child.payload);
    }
    parts.push(Buffer.from([TAG_END]));
    return { type: TAG_COMPOUND, payload: Buffer.concat(parts) };
  }

  throw new Error(`Unsupported JSON value type: ${typeof value}`);
}

// Serialize one registry entry's JSON definition to root NBT bytes.
// Root format: TAG_Compound, empty name, children, TAG_End.
function serializeEntryNBT(entryJson, registryName) {
  if (typeof entryJson !== "object" || entryJson === null || Array.isArray(entryJson)) {
    throw new Error(`Entry is not a JSON object: ${typeof entryJson}`);
  }
  if (registryName === "wolf_variant" &&
      ("wild_texture" in entryJson || "biomes" in entryJson)) {
    throw new Error(
      `wolf_variant uses pre-1.21.5 schema (wild_texture/biomes at root). ` +
      `Your data dump is from an older version. Regenerate it with the 1.21.8 server.`);
  }
  const compound = valueToNBT(entryJson, registryName, []);
  if (compound.type !== TAG_COMPOUND) {
    throw new Error(`Entry must serialize to a compound, got type ${compound.type}`);
  }
  const rootHeader = Buffer.alloc(3);
  rootHeader.writeUInt8(TAG_COMPOUND, 0);
  rootHeader.writeUInt16BE(0, 1);  // empty name
  return Buffer.concat([rootHeader, compound.payload]);
}

// --- existing VarInt / tag helpers (unchanged) ---

function writeVarInt(value) {
  const bytes = [];
  while (true) {
    if ((value & ~0x7F) === 0) { bytes.push(value); return Buffer.from(bytes); }
    bytes.push((value & 0x7F) | 0x80);
    value >>>= 7;
  }
}

async function scanDirectory(basePath, currentPath = "") {
  const entries = {};
  const items = await fs.readdir(path.join(basePath, currentPath), { withFileTypes: true });
  for (const item of items) {
    const relativePath = path.join(currentPath, item.name);
    if (item.isDirectory()) {
      Object.assign(entries, await scanDirectory(basePath, relativePath));
    } else if (item.name.endsWith(".json")) {
      const dirPath = path.dirname(relativePath);
      const registryName = dirPath === "." ? "" : dirPath;
      const entryName = path.basename(item.name, ".json");
      if (!entries[registryName]) entries[registryName] = [];
      entries[registryName].push(entryName);
    }
  }
  return entries;
}

// --- The fixed registry serializer ---

async function serializeRegistry(name, entryNames, entryDir) {
  const parts = [];
  parts.push(Buffer.from([0x07])); // Registry Data packet ID

  const nameBuf = Buffer.from(name, "utf8");
  parts.push(writeVarInt(nameBuf.length));
  parts.push(nameBuf);
  parts.push(writeVarInt(entryNames.length));

  for (const entryName of entryNames) {
    const entryBuf = Buffer.from(entryName, "utf8");
    parts.push(writeVarInt(entryBuf.length));
    parts.push(entryBuf);

    const jsonPath = path.join(entryDir, `${entryName}.json`);
    let raw;
    try {
      raw = await fs.readFile(jsonPath, "utf8");
    } catch (e) {
      throw new Error(`Missing entry file ${jsonPath}: ${e.message}`);
    }
    const jsonContent = JSON.parse(raw);
    const nbtBytes = serializeEntryNBT(jsonContent, name);

    parts.push(Buffer.from([0x01])); // has_data = true
    parts.push(nbtBytes);
  }

  const fullData = Buffer.concat(parts);
  return Buffer.concat([writeVarInt(fullData.length), fullData]);
}

// --- existing tag serializer (unchanged) ---

function serializeTags(tags) {
  const parts = [];
  parts.push(Buffer.from([0x0D]));
  parts.push(writeVarInt(Object.keys(tags).length));
  for (const type in tags) {
    const idBuf = Buffer.from(type, "utf8");
    parts.push(writeVarInt(idBuf.length), idBuf);
    parts.push(writeVarInt(Object.keys(tags[type]).length));
    for (const tag in tags[type]) {
      const tagBuf = Buffer.from(tag, "utf8");
      parts.push(writeVarInt(tagBuf.length), tagBuf);
      parts.push(writeVarInt(tags[type][tag].length));
      for (const id of tags[type][tag]) parts.push(writeVarInt(id));
    }
  }
  const fullData = Buffer.concat(parts);
  return Buffer.concat([writeVarInt(fullData.length), fullData]);
}

function toVarIntBuffer(array) {
  return Buffer.concat(array.map(writeVarInt));
}

function toCArray(buffer) {
  const hexBytes = [...buffer].map(b => `0x${b.toString(16).padStart(2, "0")}`);
  const lines = [];
  for (let i = 0; i < hexBytes.length; i += 12)
    lines.push("  " + hexBytes.slice(i, i + 12).join(", "));
  return lines.join(",\n");
}

// --- existing extractItemsAndBlocks (unchanged) ---

async function extractItemsAndBlocks() {
  const blockSource = JSON.parse(await fs.readFile(`${__dirname}/notchian/generated/reports/blocks.json`, "utf8"));
  const registriesJSON = JSON.parse(await fs.readFile(`${__dirname}/notchian/generated/reports/registries.json`, "utf8"));
  const itemSource = registriesJSON["minecraft:item"].entries;
  const blockRegistrySource = registriesJSON["minecraft:block"].entries;

  const sortedBlocks = Object.entries(blockSource);
  sortedBlocks.sort((a, b) => {
    const aState = a[1].states.find(c => c.default);
    const bState = b[1].states.find(c => c.default);
    if (!aState) return 1;
    if (!bState) return -1;
    return aState.id - bState.id;
  });

  const blocks = {}, items = {};
  for (const entry of sortedBlocks) {
    const defaultState = entry[1].states.find(c => c.default);
    if (!defaultState) continue;
    let found = false;
    for (const str of blockBlacklist) {
      if (entry[0].includes(str)) { found = true; break; }
    }
    if (found) continue;
    blocks[entry[0].replace("minecraft:", "")] = defaultState.id;
    if ("properties" in defaultState && "snowy" in defaultState.properties) {
      const snowyState = entry[1].states.find(c => c.properties.snowy);
      blocks["snowy_" + entry[0].replace("minecraft:", "")] = snowyState.id;
    }
    if ("fluid" in entry[1].definition) {
      for (let i = 1; i <= 7; i++)
        blocks[entry[0].replace("minecraft:", "") + "_" + i] = defaultState.id + i;
    }
  }
  for (const item in itemSource) items[item.replace("minecraft:", "")] = itemSource[item].protocol_id;

  const palette = {};
  const mapping = [], mappingWithOverrides = [];
  for (const block of blockWhitelist) {
    palette[block] = blocks[block];
    mapping.push(items[block] || 0);
    mappingWithOverrides.push(items[blockToItemOverrides[block]] || items[block] || 0);
    if (mapping.length === 256) break;
  }
  for (const block in blocks) {
    if (!(block in items)) continue;
    if (blockWhitelist.includes(block)) continue;
    palette[block] = blocks[block];
    mapping.push(items[block] || 0);
    mappingWithOverrides.push(items[blockToItemOverrides[block]] || items[block] || 0);
    if (mapping.length === 256) break;
  }
  const blockRegistry = {};
  for (const block in blockRegistrySource)
    blockRegistry[block.replace("minecraft:", "")] = blockRegistrySource[block].protocol_id;

  return { blocks, items, palette, mapping, mappingWithOverrides, blockRegistry };
}

// --- Main conversion ---

const requiredRegistries = [
  "cat_variant", "chicken_variant", "cow_variant", "frog_variant",
  "painting_variant", "pig_variant", "wolf_sound_variant", "wolf_variant",
  "damage_type"
];

async function convert() {
  const inputPath = __dirname + "/notchian/generated/data/minecraft";
  const outputPath = __dirname + "/__registries.c";
  const headerPath = __dirname + "/__registries.h";

  const registries = await scanDirectory(inputPath);
  const registryBuffers = [];

  for (const registry of requiredRegistries) {
    if (!(registry in registries) || registries[registry].length === 0) {
      console.error(`Missing required registry "${registry}"!`);
      return;
    }
    const entryDir = path.join(inputPath, registry);

    let entriesToSend;
    if (registry.endsWith("variant")) {
      let selected;
      if (registries[registry].includes("temperate")) {
        selected = "temperate";
      } else {
        selected = [...registries[registry]].sort((a, b) => a.length - b.length)[0];
      }
      entriesToSend = [selected];
    } else {
      entriesToSend = registries[registry];
    }
    registryBuffers.push(await serializeRegistry(registry, entriesToSend, entryDir));
  }

  // Biomes — only the required ones
  registryBuffers.push(await serializeRegistry(
    "worldgen/biome", biomes, path.join(inputPath, "worldgen/biome")));

  // Dimension types — send all three canonical ones
  const dimensionEntries = ["overworld", "the_nether", "the_end"];
  registryBuffers.push(await serializeRegistry(
    "dimension_type", dimensionEntries, path.join(inputPath, "dimension_type")));

  const fullRegistryBuffer = Buffer.concat(registryBuffers);

  const itemsAndBlocks = await extractItemsAndBlocks();
  const tagBuffer = serializeTags({
    "fluid": { "water": [1, 2], "lava": [3, 4] },
    "block": {
      "mineable/pickaxe": [
        itemsAndBlocks.blockRegistry["stone"],
        itemsAndBlocks.blockRegistry["stone_slab"],
        itemsAndBlocks.blockRegistry["cobblestone"],
        itemsAndBlocks.blockRegistry["cobblestone_slab"],
        itemsAndBlocks.blockRegistry["sandstone"],
        itemsAndBlocks.blockRegistry["sandstone_slab"],
        itemsAndBlocks.blockRegistry["ice"],
        itemsAndBlocks.blockRegistry["diamond_ore"],
        itemsAndBlocks.blockRegistry["gold_ore"],
        itemsAndBlocks.blockRegistry["redstone_ore"],
        itemsAndBlocks.blockRegistry["iron_ore"],
        itemsAndBlocks.blockRegistry["coal_ore"],
        itemsAndBlocks.blockRegistry["copper_ore"],
        itemsAndBlocks.blockRegistry["furnace"],
        itemsAndBlocks.blockRegistry["iron_block"],
        itemsAndBlocks.blockRegistry["gold_block"],
        itemsAndBlocks.blockRegistry["diamond_block"],
        itemsAndBlocks.blockRegistry["redstone_block"],
        itemsAndBlocks.blockRegistry["coal_block"],
        itemsAndBlocks.blockRegistry["copper_block"]
      ],
      "mineable/axe": [
        itemsAndBlocks.blockRegistry["oak_log"],
        itemsAndBlocks.blockRegistry["oak_planks"],
        itemsAndBlocks.blockRegistry["oak_wood"],
        itemsAndBlocks.blockRegistry["oak_slab"],
        itemsAndBlocks.blockRegistry["crafting_table"],
        itemsAndBlocks.blockRegistry["chest"]
      ],
      "mineable/shovel": [
        itemsAndBlocks.blockRegistry["grass_block"],
        itemsAndBlocks.blockRegistry["dirt"],
        itemsAndBlocks.blockRegistry["sand"],
        itemsAndBlocks.blockRegistry["snow"],
        itemsAndBlocks.blockRegistry["snow_block"],
        itemsAndBlocks.blockRegistry["mud"]
      ],
      "leaves": [itemsAndBlocks.blockRegistry["oak_leaves"]]
    },
    "item": { "planks": [itemsAndBlocks.items["oak_planks"]] }
  });

  const networkBlockPalette = toVarIntBuffer(Object.values(itemsAndBlocks.palette));

  const sourceCode = `\
#include <stdint.h>
#include "registries.h"

// Binary contents of required "Registry Data" packets
uint8_t registries_bin[] = {
${toCArray(fullRegistryBuffer)}
};
// Binary contents of "Update Tags" packets
uint8_t tags_bin[] = {
${toCArray(tagBuffer)}
};

// Block palette
uint16_t block_palette[] = { ${Object.values(itemsAndBlocks.palette).join(", ")} };
// Block palette as VarInt buffer
uint8_t network_block_palette[] = {
${toCArray(networkBlockPalette)}
};

// Block-to-item mapping
uint16_t B_to_I[] = { ${itemsAndBlocks.mappingWithOverrides.join(", ")} };
// Item-to-block mapping
uint8_t I_to_B (uint16_t item) {
  switch (item) {
    ${itemsAndBlocks.mapping.map((c, i) => c ? `case ${c}: return ${i};\n    ` : "").join("")}
    default: break;
  }
  return 0;
}
`;

  const headerCode = `\
#ifndef H_REGISTRIES
#define H_REGISTRIES
#include <stdint.h>
extern uint8_t registries_bin[${fullRegistryBuffer.length}];
extern uint8_t tags_bin[${tagBuffer.length}];
extern uint16_t block_palette[256];
extern uint8_t network_block_palette[${networkBlockPalette.length}];
extern uint16_t B_to_I[256];
uint8_t I_to_B (uint16_t item);
${Object.keys(itemsAndBlocks.palette).map((c, i) => `#define B_${c} ${i}`).join("\n")}
${Object.entries(itemsAndBlocks.items).map(c => `#define I_${c[0]} ${c[1]}`).join("\n")}
${biomes.map((c, i) => `#define W_${c} ${i}`).join("\n")}
${registries["damage_type"].map((c, i) => `#define D_${c} ${i}`).join("\n")}
#endif
`;

  await fs.writeFile(outputPath, sourceCode);
  await fs.writeFile(headerPath, headerCode);
  console.log(`Done. Wrote registries.c (${fullRegistryBuffer.length} bytes) and registries.h`);
}

convert().catch(e => { console.error(e); process.exit(1); });
