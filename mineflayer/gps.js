// This is an example that uses mineflayer-pathfinder to showcase how simple it is to walk to goals

const mineflayer = require('mineflayer')
const { pathfinder, Movements, goals: { GoalNear } } = require('mineflayer-pathfinder')

if (process.argv.length < 4 || process.argv.length > 6) {
  console.log('Usage : node gps.js <host> <port> [<name>] [<password>]')
  process.exit(1)
}

const bot = mineflayer.createBot({
  host: process.argv[2],
  port: parseInt(process.argv[3]),
  username: process.argv[4] ? process.argv[4] : 'gps',
  password: process.argv[5],
  respawn: true,
})

const RANGE_GOAL = 1 // get within this radius of the player

bot.loadPlugin(pathfinder)

bot.once('inject_allowed', () => {
  const originalLoad = bot.registry.loadDimensionCodec.bind(bot.registry)

  bot.registry.loadDimensionCodec = function (codec) {
    if (!codec || !Array.isArray(codec.entries)) {
      return originalLoad(codec)
    }

    // Match dimension_type with or without the namespace
    const isDimensionType = typeof codec.id === 'string' &&
      codec.id.includes('dimension_type')

    if (isDimensionType) {
      const hasNBT = codec.entries.some(e => e.value !== undefined && e.value !== null)
      if (!hasNBT) {
        // The server sent dimension entries without NBT.
        // Provide the standard three dimensions manually.
        const dims = {
          overworld:  { name: 'overworld',  minY: -64, height: 384 },
          the_nether: { name: 'the_nether', minY: 0,   height: 256 },
          the_end:    { name: 'the_end',    minY: 0,   height: 256 }
        }

        // prismarine-registry's canonical properties
        bot.registry.dimensionsByName = { ...dims }
        bot.registry.dimensionsById = {
          0:   dims.overworld,
          '-1': dims.the_nether,
          1:   dims.the_end
        }

        // Mineflayer's game.js also expects dimensionsArray
        bot.registry.dimensionsArray = []
        bot.registry.dimensionsArray[0]  = dims.overworld
        bot.registry.dimensionsArray[-1] = dims.the_nether
        bot.registry.dimensionsArray[1]  = dims.the_end

        return
      }
    }

    // For all other registries, filter out entries without NBT
    // to avoid the prismarine-nbt crash.
    const validEntries = codec.entries.filter(e => e.value !== undefined && e.value !== null)
    if (validEntries.length === 0) return
    return originalLoad({ ...codec, entries: validEntries })
  }
})

bot.once('spawn', () => {
  const defaultMove = new Movements(bot)

  bot.on('chat', (username, message) => {
    if (username === bot.username) return
	bot.chat("hello")
    // if (message !== 'come') return
    const target = bot.players[username]?.entity
    if (!target) {
      bot.chat("I don't see you !")
      return
    }
    const { x: playerX, y: playerY, z: playerZ } = target.position

    bot.pathfinder.setMovements(defaultMove)
    bot.pathfinder.setGoal(new GoalNear(playerX, playerY, playerZ, RANGE_GOAL))
	bot.chat("??")
  })
})
