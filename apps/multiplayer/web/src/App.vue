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
const matching = computed(() => routes.value.filter(r =>
  [r.line, r.name, r.from, r.to].join(' ').toLowerCase().includes(filter.value.trim().toLowerCase())))
const kmh = p => Math.round(p.speed * 3.6)
const progress = p => p.total ? Math.round(p.completed * 100 / p.total) : 0
const colors = ['#097c75','#cd5d36','#4461b4','#914790','#95701a','#4b8437']
const geometry = paths => paths.map(path => path.map(([x,z],i) => (i ? 'L' : 'M') + x + ',' + (-z)).join('')).join('')
let socket, retry, poll, generation = 0, dragging, directoryBusy = false
let bounds = []
const view = ref({ x: 0, z: 0, width: 1000 })
const height = computed(() => view.value.width * 0.68)
const viewBox = computed(() => [view.value.x - view.value.width/2, -view.value.z - height.value/2, view.value.width, height.value].join(' '))
const markerStyle = p => ({
  left: (50 + 100 * (p.x-view.value.x)/view.value.width) + '%',
  top: (50 - 100 * (p.z-view.value.z)/height.value) + '%',
  '--angle': p.heading + 'deg'
})
function fit(paths = bounds) {
  let west=Infinity, east=-Infinity, south=Infinity, north=-Infinity
  function include(x,z) {
    west=Math.min(x,west); east=Math.max(x,east); south=Math.min(z,south); north=Math.max(z,north)
  }
  for (const path of paths) for (const [x,z] of path) include(x,z)
  if (paths===bounds || !paths.length) for (const p of players.value) include(p.x,p.z)
  if (west===Infinity) return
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
  if (!r) return fit()
  const paths = [...r.paths]
  if (r.stops?.length) paths.push(r.stops.map(s => [s.x,s.z]))
  fit(paths.length ? paths : bounds)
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
  if(initial && players.value.length && !route.value && !bounds.length) fit()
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
  routes.value=[]; roads.value=''; bounds=[]; route.value=null; players.value=[]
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
    const variants=layer.routes.map((r,i)=>({...r,index:i,color:colors[i%colors.length],d:geometry(r.paths)}))
    bounds=layer.roads.concat(variants.flatMap(r=>r.paths))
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
  </header>
  <main>
    <h1>Map directory</h1>
    <p>{{ maps.length }} maps · {{ total }} players</p>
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
            <i></i>{{ p.line || '•' }}<em v-if="p.horn">Horn</em>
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
    <p v-else-if="loaded && !error">No maps available. Publish map vectors or connect a driver to get started.</p>
  </main>
</template>
