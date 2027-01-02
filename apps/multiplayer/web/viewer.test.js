import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { setTimeout as delay } from 'node:timers/promises'
import { JSDOM } from 'jsdom'

test('select a live driver and inspect a route without drivers', async t => {
  const dom = new JSDOM(readFileSync('dist/index.html', 'utf8'), {
    url: 'http://localhost/', runScripts: 'outside-only'
  })
  const w = dom.window, d = w.document
  t.after(() => w.close())
  const all = selector => [...d.querySelectorAll(selector)]
  const text = selector => d.querySelector(selector)?.textContent
  let socket
  w.WebSocket = class {
    constructor(url) { socket = this; this.url = url }
    close() { }
  }
  const directory = { demo: false, maps: [{ id: 'town', name: 'Town', players: 2 }, { id: 'other', name: 'Other', players: 1 }, { id: 'empty', name: 'Empty', players: 0 }] }
  const layer = {
    mapId: 'town', format: 'openbus-vectors-1', roads: [[[0, 0], [5, 10]]],
    routes: [{ line: '21', name: 'Garden', from: 'South', to: 'North', paths: [[[1, 2], [3, 4]]], stops: [{ x: 1, z: 2, name: 'South' }] }]
  }
  w.fetch = async path => ({
    ok: !path.includes('other'),
    json: async () => path.endsWith('vectors') ? layer : directory
  })
  w.eval(readFileSync('dist' + d.querySelector('script').getAttribute('src'), 'utf8'))
  await delay(0)
  assert.equal(socket.url.searchParams.get('map'), 'town')
  assert.deepEqual(all('nav b').map(b=>b.textContent), ['2 online','1 online','0 online'])
  const driver = { id: 'b', name: 'Theo', vehicle: 'MAN SD202', speed: 10, pax: 23, line: '76', completed: 2, total: 7, next: 'East', horn: true, x: 1, z: 2, heading: 30 }
  const send = () => socket.onmessage({ data: JSON.stringify({ mapId: 'town', players: [{ ...driver, id: 'a', name: 'Jo' }, driver] }) })
  send()
  await delay(0)
  all('.marker')[1].click()
  await delay(0)
  assert.match(text('article'), /Theo.*Horn.*MAN SD202.*36 km\/h.*23 pax.*2 \/ 7.*East/s)
  driver.pax = 27
  driver.completed = 3
  send()
  await delay(0)
  assert.match(text('article'), /Theo.*27 pax.*3 \/ 7/s)
  all('.tabs button')[1].click()
  await delay(0)
  all('.routes button')[1].click()
  await delay(0)
  assert.match(text('.legend'), /21.*Garden/)
  assert.equal(text('circle title'), 'South')
  assert.equal(all('.plot path')[1].getAttribute('d'), 'M1,-2L3,-4')
  all('nav button')[1].click()
  await delay(0)
  assert.equal(all('.marker').length, 0)
  assert.match(text('.caption'), /no published vectors/)
  layer.mapId = 'empty'
  all('nav button')[2].click()
  await delay(0)
  socket.onmessage({ data: JSON.stringify({mapId:'empty', players:[]}) })
  await delay(0)
  assert.match(text('aside'), /No drivers online/)
  all('.tabs button')[1].click()
  await delay(0)
  assert.match(text('.routes'), /Garden/)
})
