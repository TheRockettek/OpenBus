package main

import (
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/gorilla/websocket"
)

func pose(id, alias string) string {
	return id + "\tTest\t" + alias + "\tMAN SD202\t92\tTown\t10\t0\t25\t180\t8.5\t31\t3\t7\t1\tmodel"
}
func drive(api http.Handler, data, token string, leave bool) *httptest.ResponseRecorder {
	w := httptest.NewRecorder()
	r := httptest.NewRequest("POST", "/api/v1/drive", strings.NewReader(data))
	r.Header.Set("Content-Type", "application/x-openbus")
	r.Header.Set("X-OpenBus-Session", token)
	if leave {
		r.Header.Set("X-OpenBus-Leave", "1")
	}
	api.ServeHTTP(w, r)
	return w
}
func TestPublishedDirectory(t *testing.T) {
	h := newHub()
	for id, name := range map[string]string{"a": "Airport", "b": "Bay", "c": "Bay"} {
		h.published[id] = name
		h.layers[id] = []byte("{}")
	}
	api := h.routes()
	check := func(want []summary) {
		t.Helper()
		w := httptest.NewRecorder()
		api.ServeHTTP(w, httptest.NewRequest("GET", "/api/v1/maps", nil))
		var got struct{ Maps []summary }
		if json.Unmarshal(w.Body.Bytes(), &got) != nil || !slices.Equal(got.Maps, want) {
			t.Fatalf("directory: %s", w.Body)
		}
	}
	empty := []summary{{"a", "Airport", 0}, {"b", "Bay", 0}, {"c", "Bay", 0}}
	check(empty)
	if len(h.rooms) != 0 || string(h.frame("b")) != `{"mapId":"b","players":[]}` {
		t.Fatal("empty published room")
	}
	drive(api, pose("c", "First"), "", false)
	drive(api, pose("live", "Second"), "", false)
	drive(api, pose("live", "Third"), "", false)
	check([]summary{{"c", "Bay", 1}, {"a", "Airport", 0}, {"b", "Bay", 0}})
	h.expire(time.Now().Add(16 * time.Second))
	check(empty)
}

func TestFilterDirectory(t *testing.T) {
	h := newHub()
	publish := func(id, routes string) {
		t.Helper()
		data := fmt.Sprintf(`{"format":"openbus-vectors-1","mapId":"%s","roads":[[[3,4],[5,6]]],"routes":%s}`, id, routes)
		if err := h.publish([]byte(data), id+".json"); err != nil {
			t.Fatal(err)
		}
	}
	invalid := `{"stops":[]},{"stops":[{}]},{"aiOnly":true,"stops":[{},{}]},{"userAllowed":false,"stops":[{},{}]},{"stops":[{},{}],"profiles":{"0":{"calls":[{}]}}}`
	publish("empty", "[]")
	publish("filtered", "["+invalid+"]")
	publish("mixed", "["+invalid+`,{"line":"76","stops":[{},{}],"ibis":[{"line":7600}]}]`)
	api := h.routes()
	if drive(api, pose("filtered", "One"), "", false).Code != 200 {
		t.Fatal("hidden map should still relay drivers")
	}
	w := httptest.NewRecorder()
	api.ServeHTTP(w, httptest.NewRequest("GET", "/api/v1/maps", nil))
	var got struct{ Maps []summary }
	if json.Unmarshal(w.Body.Bytes(), &got) != nil || !slices.Equal(got.Maps, []summary{{"mixed", "mixed", 0}}) {
		t.Fatal(w.Body)
	}
	var layer struct {
		Routes []json.RawMessage
		Roads  []json.RawMessage
	}
	if json.Unmarshal(h.layers["mixed"], &layer) != nil || len(layer.Routes) != 1 || len(layer.Roads) != 1 || !strings.Contains(string(layer.Routes[0]), "7600") {
		t.Fatal("expected one route with metadata and roads")
	}
}

func TestTimedReply(t *testing.T) {
	h := newHub()
	api := h.routes()
	token := strings.TrimSpace(drive(api, pose("a", "One"), "", false).Body.String())
	w := httptest.NewRecorder()
	r := httptest.NewRequest("POST", "/api/v1/drive", strings.NewReader(pose("a", "Two")))
	r.Header.Set("Content-Type", "application/x-openbus")
	r.Header.Set("X-OpenBus-Timing", "1")
	api.ServeHTTP(w, r)
	row := strings.Split(strings.TrimSpace(w.Body.String()), "\n")
	if len(row) != 2 || !strings.HasSuffix(row[1], fmt.Sprintf("\tmodel\t%d", h.rooms["a"].drivers[token].Seen.UnixMicro())) {
		t.Fatal("expected original relay timestamp")
	}
	if strings.Count(drive(api, pose("a", "Three"), "", false).Body.String(), "\t") != 28 {
		t.Fatal("legacy peer format changed")
	}
}

func TestLive(t *testing.T) {
	h := newHub()
	api := h.routes()
	a := drive(api, pose("a", "One"), "", false)
	token := strings.TrimSpace(a.Body.String())
	if a.Code != 200 || len(token) != 40 {
		t.Fatal(a)
	}
	if drive(api, pose("b", "Other"), "", false).Body.Len() != 41 {
		t.Fatal("room leak")
	}
	b := drive(api, pose("a", "Two"), "", false)
	if !strings.Contains(b.Body.String(), "\tOne\tMAN SD202") || strings.Contains(b.Body.String(), token) {
		t.Fatal(b)
	}
	if drive(api, pose("b", "One"), token, false).Code != 410 {
		t.Fatal("wrong room")
	}
	s := httptest.NewServer(api)
	defer s.Close()
	conn, _, err := websocket.DefaultDialer.Dial("ws"+strings.TrimPrefix(s.URL, "http")+"/api/v1/live?map=a", nil)
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	conn.SetReadDeadline(time.Now().Add(4 * time.Second))
	var snapshot struct {
		MapID   string
		Players []player
	}
	if err = conn.ReadJSON(&snapshot); err != nil || len(snapshot.Players) != 2 || snapshot.MapID != "a" {
		t.Fatal(err, snapshot)
	}
	p := snapshot.Players[0]
	if !p.Horn || p.Pax != 31 || p.Speed != 8.5 || p.Completed != 3 || p.Total != 7 || p.Next != "Town" {
		t.Fatal(p)
	}
	if drive(api, pose("a", "One"), token, true).Code != 204 {
		t.Fatal("leave")
	}
	for len(snapshot.Players) != 1 {
		if err = conn.ReadJSON(&snapshot); err != nil {
			t.Fatal(err)
		}
	}
	if snapshot.Players[0].Name != "Two" {
		t.Fatal(snapshot)
	}
	h.expire(time.Now().Add(16 * time.Second))
	if h.frame("a") != nil || h.frame("b") != nil {
		t.Fatal("stale sessions")
	}
}
func TestLimits(t *testing.T) {
	h := newHub()
	api := h.routes()
	for _, v := range []string{"", pose("a", "bad\nname"), pose("../map", "name"), strings.Replace(pose("a", "P"), "8.5", "NaN", 1), strings.Repeat("a", 4096)} {
		if drive(api, v, "", false).Code != 400 {
			t.Fatal("invalid pose accepted")
		}
	}
	for i := 0; i < 70; i++ {
		r := drive(api, pose("room", "bus"), "", false)
		if r.Code != 200 || strings.Count(r.Body.String(), "\n") != min(i, 64)+1 {
			t.Fatal(i, r.Code)
		}
	}
}
func TestDriverJitter(t *testing.T) {
	h := newHub()
	api := h.routes()
	body := pose("town", "Driver")
	token := strings.TrimSpace(drive(api, body, "", false).Body.String())
	r := h.rooms["town"]
	for _, code := range []int{200, 429} {
		p := r.drivers[token]
		p.Seen = time.Now().Add(-50 * time.Millisecond)
		r.drivers[token] = p
		if got := drive(api, body, token, false).Code; got != code {
			t.Fatalf("jitter: got %d, want %d", got, code)
		}
	}
}

func TestShortHornAndExpiry(t *testing.T) {
	h := newHub()
	api := h.routes()
	body := pose("town", "Driver")
	token := strings.TrimSpace(drive(api, body, "", false).Body.String())
	r := h.rooms["town"]
	p := r.drivers[token]
	p.Seen = p.Seen.Add(-200 * time.Millisecond)
	r.drivers[token] = p
	release := strings.Replace(body, "\t1\tmodel", "\t0\tmodel", 1)
	if drive(api, release, token, false).Code != 200 || !r.drivers[token].Horn {
		t.Fatal("lost short tap")
	}
	h.expire(time.Now().Add(2 * time.Second))
	if r.drivers[token].Horn || len(r.drivers) != 1 {
		t.Fatal("horn did not expire independently")
	}
}
func TestDemo(t *testing.T) {
	h := newHub()
	h.samples()
	if len(h.rooms) != 3 || drive(h.routes(), pose("a", "One"), "", false).Code != 403 {
		t.Fatal("demo isolation")
	}
	for id, data := range h.layers {
		var layer struct {
			MapID  string
			Routes []json.RawMessage
		}
		if json.Unmarshal(data, &layer) != nil || layer.MapID != id || len(layer.Routes) == 0 {
			t.Fatal(id, string(data))
		}
	}
}
func BenchmarkFullRoom(b *testing.B) {
	h := newHub()
	api := h.routes()
	data := pose("town", "Driver")
	var token string
	for i := 0; i < 256; i++ {
		r := drive(api, data, "", false)
		if r.Code != 200 {
			b.Fatal(i, r.Code)
		}
		token = strings.SplitN(r.Body.String(), "\n", 2)[0]
	}
	if drive(api, data, "", false).Code != 429 {
		b.Fatal("room capacity")
	}
	r := h.rooms["town"]
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		p := r.drivers[token]
		p.Seen = time.Time{}
		r.drivers[token] = p
		if drive(api, data, token, false).Code != 200 {
			b.Fatal("update")
		}
	}
}
