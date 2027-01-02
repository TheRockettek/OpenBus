// OpenBus live presence relay. Only the operator supplies vector layers.
package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"math"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/gorilla/websocket"
)

type player struct {
	ID        string    `json:"id"`
	Name      string    `json:"name"`
	Vehicle   string    `json:"vehicle"`
	Line      string    `json:"line"`
	Next      string    `json:"next"`
	X         float64   `json:"x"`
	Y         float64   `json:"y"`
	Z         float64   `json:"z"`
	Heading   float64   `json:"heading"`
	Speed     float64   `json:"speed"`
	Pax       int       `json:"pax"`
	Completed int       `json:"completed"`
	Total     int       `json:"total"`
	Horn      bool      `json:"horn"`
	Model     string    `json:"-"`
	Seen      time.Time `json:"-"`
	lastHorn  time.Time
	early     time.Duration
}
type summary struct {
	ID      string `json:"id"`
	Name    string `json:"name"`
	Players int    `json:"players"`
}
type room struct {
	name    string
	drivers map[string]player // keyed by private session token
	frame   []byte
	encoded time.Time
}
type hub struct {
	sync.Mutex
	rooms     map[string]*room
	layers    map[string][]byte
	published map[string]string // approved map names, independent of active rooms
	viewers   chan struct{}
	demo      bool
}

func newHub() *hub {
	return &hub{rooms: make(map[string]*room), layers: make(map[string][]byte), published: make(map[string]string), viewers: make(chan struct{}, 512)}
}

var validID = regexp.MustCompile("^[a-zA-Z0-9_-]{1,80}$")

func parsePose(data string) (string, string, player, bool) {
	f := strings.Split(data, "\t")
	if len(f) != 16 || !validID.MatchString(f[0]) || !validID.MatchString(f[15]) {
		return "", "", player{}, false
	}
	for _, v := range f {
		if len(v) > 160 || !utf8.ValidString(v) || strings.IndexFunc(v, unicode.IsControl) >= 0 {
			return "", "", player{}, false
		}
	}
	p := player{Name: f[2], Vehicle: f[3], Line: f[4], Next: f[5], Model: f[15], Horn: f[14] == "1"}
	for i, dst := range []*float64{&p.X, &p.Y, &p.Z, &p.Heading, &p.Speed} {
		v, err := strconv.ParseFloat(f[6+i], 64)
		if err != nil || math.IsNaN(v) || math.Abs(v) > 1e7 {
			return "", "", player{}, false
		}
		*dst = v
	}
	for i, dst := range []*int{&p.Pax, &p.Completed, &p.Total} {
		v, err := strconv.Atoi(f[11+i])
		if err != nil || v < 0 || v > 10000 {
			return "", "", player{}, false
		}
		*dst = v
	}
	ok := strings.TrimSpace(f[1]) != "" && strings.TrimSpace(p.Name) != "" && p.Vehicle != "" && p.Completed <= p.Total && p.Speed >= 0 && p.Speed <= 200 && p.Heading >= 0 && p.Heading <= 360 && (p.Horn || f[14] == "0")
	return f[0], f[1], p, ok
}

func (h *hub) expire(now time.Time) {
	h.Lock()
	defer h.Unlock()
	for key, r := range h.rooms {
		for token, p := range r.drivers {
			if p.Seen.IsZero() {
				continue
			}
			age := now.Sub(p.Seen)
			if age > 15*time.Second {
				delete(r.drivers, token)
			} else if age > time.Second && p.Horn {
				p.Horn = false
				r.drivers[token] = p
			}
		}
		if len(r.drivers) == 0 {
			delete(h.rooms, key)
		}
	}
}

func (h *hub) drive(w http.ResponseWriter, req *http.Request) {
	if req.Method != "POST" || req.Header.Get("Content-Type") != "application/x-openbus" || req.Header.Get("Origin") != "" || h.demo {
		w.WriteHeader(403)
		return
	}
	data, err := io.ReadAll(http.MaxBytesReader(w, req.Body, 2048))
	key, name, p, ok := parsePose(string(data))
	if err != nil || !ok {
		w.WriteHeader(400)
		return
	}
	token := req.Header.Get("X-OpenBus-Session")
	leave := req.Header.Get("X-OpenBus-Leave") == "1"
	now := time.Now()
	h.Lock()
	r := h.rooms[key]
	if token == "" {
		if leave || (r == nil && len(h.rooms) >= 128) || (r != nil && len(r.drivers) >= 256) {
			h.Unlock()
			w.WriteHeader(429)
			return
		}
		var id [32]byte
		if _, err := rand.Read(id[:]); err != nil {
			h.Unlock()
			w.WriteHeader(503)
			return
		}
		token = hex.EncodeToString(id[:20])
		p.ID = hex.EncodeToString(id[20:])
		if r == nil {
			r = &room{name: name, drivers: map[string]player{}}
			h.rooms[key] = r
		}
	} else {
		if r == nil || r.drivers[token].ID == "" {
			h.Unlock()
			w.WriteHeader(410)
			return
		}
		old := r.drivers[token]
		if leave {
			delete(r.drivers, token)
			if len(r.drivers) == 0 {
				delete(h.rooms, key)
			}
			h.Unlock()
			w.WriteHeader(204)
			return
		}
		// Absorb a short burst of jitter without raising the sustained rate.
		p.early = max(0, old.early+75*time.Millisecond-now.Sub(old.Seen))
		if p.early > 35*time.Millisecond {
			h.Unlock()
			w.WriteHeader(429)
			return
		}
		p.ID = old.ID
		p.lastHorn = old.lastHorn
	}
	// Short taps must span at least one viewer snapshot, even at 10 Hz.
	if p.Horn {
		p.lastHorn = now
	} else {
		p.Horn = now.Sub(p.lastHorn) < 400*time.Millisecond
	}
	p.Seen = now
	r.drivers[token] = p
	// Share only the nearest peers with each game. Keep sorting and writes outside the lock.
	peers := make([]player, 0, len(r.drivers))
	for _, other := range r.drivers {
		if other.ID != p.ID {
			peers = append(peers, other)
		}
	}
	h.Unlock()
	distance := func(a player) float64 { x, z := p.X-a.X, p.Z-a.Z; return x*x + z*z }
	sort.Slice(peers, func(i, j int) bool {
		a, b := distance(peers[i]), distance(peers[j])
		return a < b || a == b && peers[i].ID < peers[j].ID
	})
	w.Header().Set("Content-Type", "text/plain; charset=utf-8")
	fmt.Fprintln(w, token)
	timed := req.Header.Get("X-OpenBus-Timing") == "1"
	for _, a := range peers[:min(64, len(peers))] {
		fmt.Fprintf(w, "%s\t%s\t%s\t%s\t%s\t%g\t%g\t%g\t%g\t%g\t%d\t%d\t%d\t%t\t%s", a.ID, a.Name, a.Vehicle, a.Line, a.Next, a.X, a.Y, a.Z, a.Heading, a.Speed, a.Pax, a.Completed, a.Total, a.Horn, a.Model)
		if timed {
			fmt.Fprintf(w, "\t%d", a.Seen.UnixMicro())
		}
		fmt.Fprintln(w)
	}
}

// Reuse a single encoded snapshot for each room across concurrent spectators.
func (h *hub) frame(key string) []byte {
	h.Lock()
	defer h.Unlock()
	r := h.rooms[key]
	if r == nil {
		if h.layers[key] != nil {
			return []byte(`{"mapId":"` + key + `","players":[]}`)
		}
		return nil
	}
	if r.frame != nil && time.Since(r.encoded) < 180*time.Millisecond {
		return r.frame
	}
	players := make([]player, 0, len(r.drivers))
	for _, p := range r.drivers {
		players = append(players, p)
	}
	sort.Slice(players, func(i, j int) bool { return players[i].ID < players[j].ID })
	r.frame, _ = json.Marshal(map[string]any{"mapId": key, "players": players})
	r.encoded = time.Now()
	return r.frame
}

func (h *hub) watch(w http.ResponseWriter, req *http.Request) {
	key := req.URL.Query().Get("map")
	if h.frame(key) == nil {
		http.NotFound(w, req)
		return
	}
	select {
	case h.viewers <- struct{}{}:
		defer func() { <-h.viewers }()
	default:
		w.WriteHeader(503)
		return
	}
	upgrade := websocket.Upgrader{HandshakeTimeout: 5 * time.Second}
	conn, err := upgrade.Upgrade(w, req, nil)
	if err != nil {
		return
	}
	defer conn.Close()
	conn.SetReadLimit(128)
	done := make(chan struct{})
	go func() {
		defer close(done)
		for {
			if _, _, err := conn.ReadMessage(); err != nil {
				return
			}
		}
	}()
	tick := time.NewTicker(250 * time.Millisecond)
	defer tick.Stop()
	for {
		frame := h.frame(key)
		if frame == nil {
			return
		}
		conn.SetWriteDeadline(time.Now().Add(3 * time.Second))
		if conn.WriteMessage(websocket.TextMessage, frame) != nil {
			return
		}
		select {
		case <-done:
			return
		case <-tick.C:
		}
	}
}

func (h *hub) routes() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("/api/v1/drive", h.drive)
	mux.HandleFunc("/api/v1/live", h.watch)
	mux.HandleFunc("/api/v1/maps", func(w http.ResponseWriter, r *http.Request) {
		if r.Method != "GET" {
			w.WriteHeader(405)
			return
		}
		h.Lock()
		maps := make([]summary, 0, len(h.published))
		for key, name := range h.published {
			count := 0
			if room := h.rooms[key]; room != nil {
				count = len(room.drivers)
			}
			maps = append(maps, summary{key, name, count})
		}
		h.Unlock()
		sort.Slice(maps, func(i, j int) bool {
			if maps[i].Players != maps[j].Players {
				return maps[i].Players > maps[j].Players
			}
			return maps[i].Name < maps[j].Name || maps[i].Name == maps[j].Name && maps[i].ID < maps[j].ID
		})
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]any{"demo": h.demo, "maps": maps})
	})
	mux.HandleFunc("/api/v1/maps/", func(w http.ResponseWriter, r *http.Request) {
		if r.Method != "GET" {
			w.WriteHeader(405)
			return
		}
		id, kind, _ := strings.Cut(strings.TrimPrefix(r.URL.Path, "/api/v1/maps/"), "/")
		var data []byte
		switch kind {
		case "players":
			data = h.frame(id)
		case "vectors":
			data = h.layers[id]
		}
		if data == nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		w.Write(data)
	})
	mux.Handle("/api/", http.NotFoundHandler())
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		mux.ServeHTTP(w, r)
	})
}

// Filter once at startup, leaving the large road layer and any unknown fields intact.
func (h *hub) publish(data []byte, filename string) error {
	var layer struct {
		MapID, Format, Name string
		Routes              []json.RawMessage
	}
	if err := json.Unmarshal(data, &layer); err != nil {
		return err
	}
	if _, exists := h.layers[layer.MapID]; exists || layer.Format != "openbus-vectors-1" || !validID.MatchString(layer.MapID) {
		return fmt.Errorf("invalid format or duplicate map ID")
	}
	kept := layer.Routes[:0]
	for _, raw := range layer.Routes {
		var route struct {
			Stops       []struct{}
			AIOnly      bool
			UserAllowed *bool
			Profiles    map[string]struct{ Calls []struct{} }
		}
		if err := json.Unmarshal(raw, &route); err != nil {
			return err
		}
		if route.AIOnly || (route.UserAllowed != nil && !*route.UserAllowed) || len(route.Stops) < 2 {
			continue
		}
		// Old exports included non-stopping waypoints in the marker count.
		playable := len(route.Profiles) == 0
		for _, profile := range route.Profiles {
			if len(profile.Calls) >= 2 {
				playable = true
				break
			}
		}
		if playable {
			kept = append(kept, raw)
		}
	}
	if len(kept) == 0 {
		h.layers[layer.MapID] = nil
		return nil
	}
	if len(kept) != len(layer.Routes) {
		var fields map[string]json.RawMessage
		if err := json.Unmarshal(data, &fields); err != nil {
			return err
		}
		routes, err := json.Marshal(kept)
		if err != nil {
			return err
		}
		fields["routes"] = routes
		data, err = json.Marshal(fields)
		if err != nil {
			return err
		}
	}
	if strings.TrimSpace(layer.Name) == "" {
		layer.Name = strings.TrimSuffix(filename, ".json")
	}
	h.layers[layer.MapID] = data
	h.published[layer.MapID] = layer.Name
	return nil
}

func main() {
	listen := flag.String("listen", "127.0.0.1:8080", "HTTP listen address")
	demo := flag.Bool("demo", false, "serve only fictional players and routes")
	dir := flag.String("maps", "", "directory of approved vector JSON files")
	flag.Parse()
	h := newHub()
	if *demo {
		h.samples()
	} else if *dir != "" {
		files, err := os.ReadDir(*dir)
		if err != nil {
			log.Fatal(err)
		}
		for _, file := range files {
			if !file.Type().IsRegular() || filepath.Ext(file.Name()) != ".json" {
				continue
			}
			data, err := os.ReadFile(filepath.Join(*dir, file.Name()))
			if err != nil {
				log.Fatal(err)
			}
			if err := h.publish(data, file.Name()); err != nil {
				log.Fatalf("Invalid map %s: %v", file.Name(), err)
			}
		}
	}
	go func() {
		for now := range time.Tick(time.Second) {
			h.expire(now)
		}
	}()
	mux := http.NewServeMux()
	mux.Handle("/api/", h.routes())
	if _, err := os.Stat("web/dist/index.html"); err == nil {
		mux.Handle("/", http.FileServer(http.Dir("web/dist")))
	}
	server := http.Server{Addr: *listen, Handler: mux, ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 10 * time.Second, WriteTimeout: 15 * time.Second, IdleTimeout: 60 * time.Second, MaxHeaderBytes: 16384}
	log.Printf("OpenBus on %s (demo=%v)", *listen, *demo)
	log.Fatal(server.ListenAndServe())
}
