<script setup>
import { computed, onMounted, onUnmounted, ref, shallowRef } from 'vue'

const maps = ref([]), room = ref(null), players = ref([]), selected = ref('')
const demo = ref(false), online = ref(false), error = ref(''), filter = ref('')
const routes = shallowRef([]), roads = ref(''), route = shallowRef(null)
const tab = ref('Drivers'), status = ref('Connecting'), loaded = ref(false)
const focus = computed(() => players.value.find(p => p.id === selected.value))
const total = computed(() => maps.value.reduce((sum, m) => sum + m.players, 0))
const duplicateNames = computed(() => {
  const seen = new Set(), repeated = new Set()
  for (const {name} of maps.value) {
    if (seen.has(name)) repeated.add(name)
    seen.add(name)
  }
  return repeated
})
const visible = computed(() => (route.value ? [route.value] : routes.value))
const routeLabel = r => [r.line,r.name || r.to].filter(Boolean).join(' · ')
const departureIndex = ref(0)
const departure = computed(() => route.value?.departures?.[departureIndex.value])
const profile = computed(() => route.value?.profiles?.[departure.value?.profile])
const pad = (value, size=2) => String(value).padStart(size,'0')
function serviceTime(seconds) {
  return [Math.floor(seconds/3600), Math.floor(seconds/60)%60, seconds%60].map(n=>pad(n)).join(':')
}
function serviceDays(mask) {
  const days = mask & 127
  const labels = ['Mon','Tue','Wed','Thu','Fri','Sat','Sun']
  const terms = []
  if (days===127) terms.push('Mon–Sun')
  else if (days===31) terms.push('Mon–Fri')
  else if (days===96) terms.push('Sat–Sun')
  else terms.push(...labels.filter((_,i)=>days & (1<<i)))
  if (mask & 128) terms.push('Public holidays')
  if ((mask & 768)===256) terms.push('School term')
  if ((mask & 768)===512) terms.push('School holidays')
  return terms.join(' · ') || 'No operating days'
}
const lineOrder = new Intl.Collator('en', { numeric: true, sensitivity: 'base' })
// Sort the directory once per layer, keeping the map's drawing order intact.
const sortedRoutes = computed(() => [...routes.value].sort((a, b) => {
  if (!a.line || !b.line) return Number(!!b.line) - Number(!!a.line)
  return lineOrder.compare(a.line, b.line)
}))
const matching = computed(() => sortedRoutes.value.filter(r =>
  [r.line, r.name, r.from, r.to].join(' ').toLowerCase().includes(filter.value.trim().toLowerCase())))
const kmh = p => Math.round(p.speed * 3.6)
const progress = p => p.total ? Math.round(p.completed * 100 / p.total) : 0
const colors = ['#097c75','#cd5d36','#4461b4','#914790','#95701a','#4b8437']
const geometry = paths => paths.map(path => path.map(([x,z],i) => (i ? 'L' : 'M') + x + ',' + (-z)).join('')).join('')
let socket, retry, poll, generation = 0, dragging, directoryBusy = false
let networkBounds, roadBounds
const view = ref({ x: 0, z: 0, width: 1000 })
const height = computed(() => view.value.width * 0.68)
const viewBox = computed(() => [view.value.x - view.value.width/2, -view.value.z - height.value/2, view.value.width, height.value].join(' '))
const markerStyle = p => ({
  left: (50 + 100 * (p.x-view.value.x)/view.value.width) + '%',
  top: (50 - 100 * (p.z-view.value.z)/height.value) + '%',
  '--angle': p.heading + 'deg'
})
function extent({paths=[], stops=[], boxes=[]}) {
  let west=Infinity, east=-Infinity, south=Infinity, north=-Infinity
  function include(x,z) {
    if (!Number.isFinite(x) || !Number.isFinite(z)) return
    west=Math.min(x,west); east=Math.max(x,east); south=Math.min(z,south); north=Math.max(z,north)
  }
  for (const path of paths) for (const [x,z] of path) include(x,z)
  for (const p of stops) include(p.x,p.z)
  for (const box of boxes) {
    if (!box) continue
    include(box.west,box.south)
    include(box.east,box.north)
  }
  if (west===Infinity) return
  return {west,east,south,north}
}
function fit() {
  const box = route.value?.bounds ?? networkBounds ?? extent({stops:players.value,boxes:[roadBounds]})
  if (!box) return
  const {west,east,south,north} = box
  view.value={x:(east+west)/2,z:(south+north)/2,width:Math.max(400,east-west,(north-south)/0.68)*1.18}
}
function zoom(factor) { view.value.width = Math.max(70,Math.min(2e7,view.value.width * factor)) }
function begin(e) {
  if(e.button || e.target.closest('button')) return
  e.currentTarget.setPointerCapture(e.pointerId)
  dragging={x:e.clientX,y:e.clientY,start:{...view.value}}
}
function pan(e) {
  if(!dragging) return
  const step=dragging.start.width/e.currentTarget.clientWidth
  view.value.x=dragging.start.x-(e.clientX-dragging.x)*step
  view.value.z=dragging.start.z+(e.clientY-dragging.y)*step
}
function pick(p, center=false) {
  selected.value=p.id
  tab.value='Drivers'
  if(center) {view.value.x=p.x; view.value.z=p.z}
}
function chooseRoute(r) {
  route.value=r
  departureIndex.value=0
  fit()
}
async function get(path) {
  const res=await fetch('/api/v1/maps'+path)
  if(!res.ok) throw Error('Map unavailable')
  return res.json()
}
function apply(frame) {
  if(frame.mapId!==room.value?.id) return
  const initial=!players.value.length
  players.value=frame.players
  if(!focus.value) selected.value=players.value[0]?.id || ''
  if(initial && players.value.length && !networkBounds && !roadBounds) fit()
}
function connect(id,g) {
  if(g!==generation) return
  const url=new URL('/api/v1/live',location.href)
  url.protocol=location.protocol==='https:'?'wss:':'ws:'
  url.searchParams.set('map',id)
  socket=new WebSocket(url)
  socket.onmessage=e=>{
    if(g!==generation)return
    online.value=true
    apply(JSON.parse(e.data))
  }
  socket.onclose=()=>{
    if(g!==generation)return
    online.value=false
    players.value=[]
    retry=setTimeout(()=>connect(id,g),2000)
  }
}
async function open(m) {
  const g=++generation
  clearTimeout(retry)
  socket?.close()
  room.value=m
  tab.value='Drivers'; filter.value=''; selected.value=''
  routes.value=[]; roads.value=''; networkBounds=roadBounds=undefined; route.value=null; players.value=[]
  online.value=false
  if(!m) return
  const base='/'+encodeURIComponent(m.id)
  if(!demo.value) connect(m.id,g)
  else get(base+'/players').then(frame=>{if(g===generation)apply(frame)}).catch(()=>{if(g===generation)error.value='Sample positions unavailable.'})
  status.value='Loading vectors'
  try {
    const layer=await get(base+'/vectors')
    if(g!==generation)return
    if(layer.mapId!==m.id || layer.format!=='openbus-vectors-1') throw Error()
    roads.value=geometry(layer.roads)
    const variants=layer.routes.map((r,i)=>({
      ...r,index:i,color:colors[i%colors.length],d:geometry(r.paths),bounds:extent(r)
    }))
    networkBounds=extent({boxes:variants.map(r=>r.bounds)})
    if (!networkBounds) roadBounds=extent({paths:layer.roads})
    routes.value=variants
    status.value=demo.value?'Illustrative network':'Map vectors'
    fit()
  } catch {
    if(g===generation)status.value='Position grid · no published vectors'
  }
}
async function refresh() {
  if(directoryBusy)return
  directoryBusy=true
  try {
    const data=await get('')
    const changed=data.demo!==demo.value
    maps.value=data.maps
    demo.value=data.demo
    const current=maps.value.find(m=>m.id===room.value?.id)
    if(changed || !current) open(current || maps.value[0] || null)
    else room.value=current
    error.value=''
  } catch {error.value='Directory unavailable. Retrying…'}
  finally {loaded.value=true;directoryBusy=false}
}
onMounted(()=>{refresh();poll=setInterval(refresh,4000)})
onUnmounted(()=>{generation++;clearInterval(poll);clearTimeout(retry);socket?.close()})
</script>

<template>
  <header>
    <svg width="34" height="34" viewBox="0 0 34 34" aria-hidden="true">
      <rect width="34" height="34" rx="9" fill="#baf778"/>
      <rect x="8" y="6" width="18" height="21" rx="4" fill="#132e31"/>
      <path stroke="#baf778" stroke-width="7" d="M11 14h12"/>
      <path stroke="#baf778" stroke-width="3" d="M11 22h3m6 0h3"/>
    </svg>
    <strong>OpenBus</strong><span>Multiplayer</span>
    <small>{{ demo ? 'Sample data' : online ? '● Live' : room ? 'Connecting…' : 'Directory' }}</small>
    <div class="community">
      <a href="https://github.com/TheRockettek/OpenBus" target="_blank" rel="noopener noreferrer"
         aria-label="OpenBus on GitHub (opens in a new tab)">
        <svg width="18" height="18" viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
          <path d="m6 5-5 5 5 5m8-10 5 5-5 5M12 3 8 17"/>
        </svg>
        GitHub
      </a>
      <a href="https://discord.gg/XkutEy5wc" target="_blank" rel="noopener noreferrer"
         aria-label="Join OpenBus on Discord (opens in a new tab)">
        <svg width="18" height="18" viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linejoin="round" aria-hidden="true">
          <path d="M5 3h10a3 3 0 0 1 3 3v6a3 3 0 0 1-3 3H9l-5 3v-3a3 3 0 0 1-2-3V6a3 3 0 0 1 3-3Z"/>
          <path d="M6 9h.1m3.9 0h.1m3.9 0h.1" stroke-width="2.2" stroke-linecap="round"/>
        </svg>
        Discord
      </a>
    </div>
  </header>
  <main>
    <div class="directory-heading">
      <div>
        <h1>Map directory</h1>
        <p>{{ maps.length }} maps · {{ total }} players</p>
      </div>
      <a class="missing-map" href="https://github.com/TheRockettek/OpenBus/issues/new?template=missing-map-from-map-directory.md"
         target="_blank" rel="noopener noreferrer" aria-label="Report a missing map on GitHub (opens in a new tab)">
        Report a missing map
        <svg width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
          <path d="M9 2h5v5M14 2 7 9M6 3H2v11h11v-4"/>
        </svg>
      </a>
    </div>
    <div v-if="error" role="alert">{{ error }} <button @click="refresh">Retry</button></div>
    <nav aria-label="Maps">
      <button v-for="m in maps" :key="m.id" :title="m.id" :aria-pressed="room?.id===m.id" @click="open(m)">
        <span>{{ m.name }} <small v-if="duplicateNames.has(m.name)">{{ m.id.slice(0,6) }}</small></span>
        <b :class="{occupied:m.players>0}">{{ m.players }} {{ demo ? 'sample' : 'online' }}</b>
      </button>
    </nav>
    <section v-if="room">
      <div class="map">
        <div class="plot" @wheel.prevent="zoom($event.deltaY>0?1.2:1/1.2)" @pointerdown="begin" @pointermove="pan" @lostpointercapture="dragging=null">
          <svg :viewBox="viewBox" role="img" :aria-label="room.name+' route map'">
            <path :d="roads" stroke="#fff" stroke-width="4" fill="none" vector-effect="non-scaling-stroke"/>
            <path v-for="r in visible" :key="r.index" :d="r.d" :stroke="r.color" :opacity="route?1:.75" :stroke-width="route?5:2.5" vector-effect="non-scaling-stroke" fill="none" stroke-linejoin="round" stroke-linecap="round"/>
            <circle v-for="(stop,i) in route?.stops" :key="i" :cx="stop.x" :cy="-stop.z" :r="view.width/160" fill="white" :stroke="route.color" stroke-width="2" vector-effect="non-scaling-stroke"><title>{{ stop.name }}</title></circle>
          </svg>
          <button v-for="p in players" :key="p.id" class="marker" :style="markerStyle(p)"
            :aria-pressed="selected===p.id" :aria-label="p.name+', '+p.vehicle" :title="p.name+' · '+p.vehicle" @click="pick(p)">
            <svg viewBox="-22 -22 44 44" aria-hidden="true">
              <rect x="-8.5" y="-14" width="17" height="28" :fill="p.horn ? '#ffbd32' : '#009b86'" stroke="#132e31" stroke-width="1.5"/>
              <polygon points="0,-21 7,-12 -7,-12" fill="white" stroke="#132e31" stroke-width="1.5"/>
              <text transform="rotate(-90)" text-anchor="middle" dy=".35em"
                :textLength="p.line?.length > 3 ? 24 : undefined" lengthAdjust="spacingAndGlyphs">{{ p.line }}</text>
            </svg>
            <em v-if="p.horn">Horn</em>
          </button>
          <span class="caption">{{ status }} · {{ Math.round(view.width) }} m across</span>
          <div class="zoom"><button aria-label="Zoom in" @click="zoom(.65)">+</button><button aria-label="Zoom out" @click="zoom(1.5)">−</button><button @click="fit()">Fit</button></div>
        </div>
        <div class="legend">
          <strong>{{ route ? routeLabel(route) : 'All routes' }}</strong>
          <span v-if="route && !route.d">No path available</span>
          <button v-if="route" @click="chooseRoute(null)">Show all</button>
          <span v-else>{{ routes.length }} variants · North up</span>
        </div>
      </div>
      <aside>
        <h2>{{ room.name }}</h2>
        <div class="tabs"><button v-for="t in ['Drivers','Routes']" :key="t" :aria-pressed="tab===t" @click="tab=t">{{ t }} · {{ t==='Drivers'?players.length:routes.length }}</button></div>
        <template v-if="tab==='Drivers'">
          <article v-if="focus">
            <small>{{ focus.name }} · {{ focus.line || 'Free drive' }} <em v-if="focus.horn">Horn</em></small>
            <h3>{{ focus.vehicle }}</h3>
            <div class="stats"><span><b>{{ kmh(focus) }}</b> km/h</span><span><b>{{ focus.pax }}</b> pax</span></div>
            <template v-if="focus.total">
              <progress :max="focus.total" :value="focus.completed" aria-label="Route progress"></progress>
              <small>{{ focus.completed }} / {{ focus.total }} stops · {{ progress(focus) }}%</small>
              <small>{{ focus.next ? 'Next · '+focus.next : focus.completed===focus.total?'Route complete':'' }}</small>
            </template>
            <small v-else>Free drive · no scheduled stops</small>
          </article>
          <div class="list">
            <button class="row" v-for="p in players" :key="p.id" :aria-pressed="selected===p.id" @click="pick(p,true)">
              <b>{{ p.line || '–' }}</b><span>{{ p.name }}<small>{{ p.vehicle }}</small></span><em v-if="p.horn">Horn</em>
            </button>
          </div>
          <p v-if="!players.length">{{ online ? 'No drivers online' : 'Waiting for positions…' }}</p>
        </template>
        <div v-else-if="route" class="schedule">
          <button class="back" @click="chooseRoute(null)">← All routes</button>
          <h3>{{ routeLabel(route) }}</h3>
          <small>{{ [route.from,route.to].filter(Boolean).join(' → ') }}</small>
          <h4>IBIS codes</h4>
          <table v-if="route.ibis?.length" class="codes" aria-label="IBIS codes">
            <thead><tr><th>Line</th><th>Route</th><th>Destination</th></tr></thead>
            <tbody><tr v-for="(code,i) in route.ibis" :key="i">
              <td>{{ pad(code.line,5) }}</td><td>{{ pad(code.route) }}</td><td>{{ pad(code.destination,3) }}</td>
            </tr></tbody>
          </table>
          <small v-else>No matching IBIS codes published.</small>
          <h4>Timetable</h4>
          <template v-if="departure">
            <label for="departure">Departure ({{ route.departures.length }})</label>
            <select id="departure" v-model="departureIndex">
              <option v-for="(run,i) in route.departures" :key="i" :value="i">
                {{ serviceTime(run.time) }} · {{ serviceDays(run.days) }} · {{ run.tour }}
              </option>
            </select>
            <small>{{ serviceDays(departure.days) }}</small>
            <small>Tour {{ departure.tour }}<template v-if="profile?.name"> · {{ profile.name }}</template></small>
            <div v-if="profile?.calls?.length" class="calls">
              <table aria-label="Scheduled stop times">
                <thead><tr><th>Stop</th><th>Arrive</th><th>Depart</th></tr></thead>
                <tbody><tr v-for="(call,i) in profile.calls" :key="i">
                  <td>{{ call.name }}</td>
                  <td>{{ serviceTime(departure.time+call.arrival) }}</td>
                  <td>{{ serviceTime(departure.time+call.departure) }}</td>
                </tr></tbody>
              </table>
            </div>
            <small v-else>No passenger calls published.</small>
          </template>
          <small v-else>No timetable published for this route.</small>
        </div>
        <template v-else>
          <input v-model="filter" placeholder="Find a line or destination" aria-label="Filter routes"/>
          <div class="list routes">
            <button class="row" :aria-pressed="!route" @click="chooseRoute(null)">All routes</button>
            <button v-for="r in matching" :key="r.index" class="row" :aria-pressed="route===r" @click="chooseRoute(r)">
              <b :style="{background:r.color}">{{ r.line || '–' }}</b><span>{{ [r.from,r.to].filter(Boolean).join(' → ') || r.name }}<small>{{ r.name }} {{ r.stops?.length ? '· '+r.stops.length+' stops' : '' }}</small></span>
            </button>
          </div>
          <p v-if="!matching.length">{{ routes.length?'No matching routes.':'No routes published for this map.' }}</p>
        </template>
      </aside>
    </section>
    <p v-else-if="loaded && !error">No maps with passenger routes are available yet.</p>
  </main>
</template>
