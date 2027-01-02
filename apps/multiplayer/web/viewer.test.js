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
    mapId: 'town', format: 'openbus-vectors-1', roads: [[[0, 0], [50000, 10]]],
    routes: [{ line: '21', name: 'Garden', from: 'South', to: 'North',
      ibis: [{line:2100,route:2,destination:7}],
      profiles: {0:{name:'Night', calls:[{name:'Garden',arrival:120,departure:180}]},
                 1:{name:'Express', calls:[{name:'North',arrival:60,departure:60}]}},
      departures: [{time:86340,days:31,profile:0,tour:'A'}, {time:90000,days:96,profile:1,tour:'B'}],
      paths: [[[1, 2], [3, 4]]], stops: [{ x: 1, z: 2, name: 'South' }] },
      {line:'22', name:'Park', paths:[], stops:[{x:1001,z:2,name:'Park'}]},
      ...['N10','100','2A','N2','2','10','21'].map(line=>({line,name:'Return',paths:[],stops:[]}))]
  }
  w.fetch = async path => ({
    ok: !path.includes('other'),
    json: async () => path.endsWith('vectors') ? layer : directory
  })
  w.eval(readFileSync('dist' + d.querySelector('script').getAttribute('src'), 'utf8'))
  await delay(0)
  const community = all('header a')
  assert.deepEqual(community.map(a=>[a.textContent.trim(),a.href]), [
    ['GitHub','https://github.com/TheRockettek/OpenBus'],
    ['Discord','https://discord.gg/XkutEy5wc']
  ])
  for (const link of community) {
    assert.equal(link.target,'_blank')
    assert.ok(link.relList.contains('noopener'))
  }
  const report = d.querySelector('.directory-heading a')
  assert.equal(report.href,'https://github.com/TheRockettek/OpenBus/issues/new?template=missing-map-from-map-directory.md')
  assert.equal(report.target,'_blank')
  assert.ok(report.relList.contains('noopener'))
  assert.equal(socket.url.searchParams.get('map'), 'town')
  const viewport = () => d.querySelector('.plot svg').getAttribute('viewBox').split(' ').map(Number)
  const overview = viewport()
  assert.equal(overview[2],1180,'fit paths and stops-only routes, ignoring stray roads')
  assert.equal(overview[0]+overview[2]/2,501)
  assert.match(all('.plot path')[0].getAttribute('d'),/50000/,'retain distant road geometry')
  assert.deepEqual(all('nav b').map(b=>b.textContent), ['2 online','1 online','0 online'])
  const driver = { id: 'b', name: 'Theo', vehicle: 'MAN SD202', speed: 10, pax: 23, line: '76', completed: 2, total: 7, next: 'East', horn: true, x: 1, z: 2, heading: 30 }
  const send = () => socket.onmessage({ data: JSON.stringify({ mapId: 'town', players: [{ ...driver, id: 'a', name: 'Jo' }, driver] }) })
  send()
  await delay(0)
  const marker = all('.marker')[1]
  assert.equal(marker.style.getPropertyValue('--angle'), '30deg')
  assert.equal(marker.querySelector('rect').getAttribute('fill'), '#ffbd32')
  assert.equal(marker.querySelector('polygon').getAttribute('fill'), 'white')
  assert.equal(marker.querySelector('text').textContent, '76')
  marker.click()
  await delay(0)
  assert.match(text('article'), /Theo.*Horn.*MAN SD202.*36 km\/h.*23 pax.*2 \/ 7.*East/s)
  driver.horn = false
  driver.heading = 180
  driver.pax = 27
  driver.completed = 3
  send()
  await delay(0)
  assert.equal(marker.getAttribute('aria-pressed'), 'true')
  assert.equal(marker.style.getPropertyValue('--angle'), '180deg')
  assert.equal(marker.querySelector('rect').getAttribute('fill'), '#009b86')
  assert.match(text('article'), /Theo.*27 pax.*3 \/ 7/s)
  all('.tabs button')[1].click()
  await delay(0)
  assert.deepEqual(all('.routes b').map(b=>b.textContent),
    ['2','2A','10','21','21','22','100','N2','N10'])
  all('.routes button')[4].click()
  await delay(0)
  assert.match(text('.legend'), /21.*Garden/)
  assert.equal(viewport()[2],472,'selected route fits independently')
  d.querySelector('[aria-label="Zoom out"]').click()
  await delay(0)
  all('.zoom button')[2].click()
  await delay(0)
  assert.equal(viewport()[2],472,'Fit respects the selected route')
  assert.equal(text('circle title'), 'South')
  assert.equal(all('.plot path')[1].getAttribute('d'), 'M1,-2L3,-4')
  assert.deepEqual(all('.codes td').map(el=>el.textContent), ['02100','02','007'])
  assert.deepEqual(all('.calls td').map(el=>el.textContent), ['Garden','24:01:00','24:02:00'])
  const departure=d.querySelector('#departure')
  departure.selectedIndex=1
  departure.dispatchEvent(new w.Event('change'))
  await delay(0)
  assert.match(text('.schedule'), /Tour B.*Express/s)
  assert.deepEqual(all('.calls td').map(el=>el.textContent), ['North','25:01:00','25:01:00'])
  d.querySelector('.back').click()
  await delay(0)
  assert.equal(all('.schedule').length,0)
  assert.deepEqual(viewport(),overview,'All routes restores the network view')
  all('nav button')[1].click()
  await delay(0)
  assert.equal(all('.marker').length, 0)
  assert.match(text('.caption'), /no published vectors/)
  socket.onmessage({data:JSON.stringify({mapId:'other',players:[{...driver,x:9000}]})})
  await delay(0)
  assert.equal(viewport()[0]+viewport()[2]/2,9000,'grid follows the first driver')
  layer.mapId = 'empty'
  layer.routes.length=1
  layer.routes[0].paths=[]
  layer.routes[0].stops=[]
  delete layer.routes[0].departures
  delete layer.routes[0].ibis
  all('nav button')[2].click()
  await delay(0)
  socket.onmessage({ data: JSON.stringify({mapId:'empty', players:[]}) })
  await delay(0)
  assert.match(text('aside'), /No drivers online/)
  assert.equal(viewport()[2],59000,'roads provide a fallback when routes have no coordinates')
  all('.tabs button')[1].click()
  await delay(0)
  assert.match(text('.routes'), /Garden/)
  all('.routes button')[1].click()
  await delay(0)
  assert.match(text('.schedule'), /No matching IBIS codes published.*No timetable published/s)
})
