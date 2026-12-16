const mc = require('minecraft-protocol')

const client = mc.createClient({
  host: 'localhost',
  port: 25565,
  username: 'Bot',
  auth: 'offline',
  version: '1.21.8'
})

client.on('packet', (data, meta) => {
  if (meta.name === 'registry_data') {
    console.log('registry id:', data.id)
    console.log('entry count:', data.entries?.length)
    console.log('first entry:', data.entries?.[0])
  }
})

client.on('state', state => console.log('STATE:', state))
client.on('error', err => console.error('CLIENT ERROR:', err))
client.on('end', reason => console.log('END:', reason))
