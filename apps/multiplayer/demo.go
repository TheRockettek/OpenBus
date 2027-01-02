package main

import "fmt"

func (h *hub) samples() {
	h.demo = true
	add := func(key, name string, drivers ...player) {
		r := &room{name: name, drivers: make(map[string]player)}
		for i, p := range drivers {
			p.ID = fmt.Sprint(i + 1)
			r.drivers[p.ID] = p
		}
		h.rooms[key] = r
		h.published[key] = name
		h.layers[key] = []byte(`{"format":"openbus-vectors-1","mapId":"` + key + `","roads":[[[0,160],[1000,160]],[[0,430],[1000,430]],[[100,0],[100,600]],[[810,0],[810,600]],[[330,0],[330,600]],[[480,0],[480,600]],[[0,340],[1000,340]],[[0,550],[950,550],[950,0]],[[0,60],[1000,60]],[[610,60],[610,550]],[[0,250],[1000,250]]],"routes":`)
	}
	add("kowloon-demo", "Kowloon",
		player{Name: "Maya", Vehicle: "Enviro500 MMC", Line: "8P", X: 210, Z: 430, Heading: 90, Speed: 9.8, Pax: 43, Completed: 2, Total: 5, Next: "Harbour Road"},
		player{Name: "Theo", Vehicle: "Volvo B9TL", Line: "6", X: 480, Z: 300, Heading: 180, Horn: true, Speed: 2.1, Pax: 27, Completed: 4, Total: 12, Next: "Pier"},
		player{Name: "Sana", Vehicle: "Citybus E400", Line: "8A", X: 750, Z: 160, Heading: 270, Speed: 7.6, Pax: 61, Completed: 6, Total: 9, Next: "Market"},
		player{Name: "Leon", Vehicle: "MAN A22", Line: "13X", X: 810, Z: 455, Heading: 0, Speed: 0, Pax: 0, Total: 8, Next: "Terminus"})
	add("berlin-demo", "Berlin-Spandau", player{Name: "Kim", Vehicle: "MAN NG272", Line: "5", X: 330, Z: 160, Total: 15, Completed: 5, Pax: 12}, player{Name: "Jo", Vehicle: "MAN SD202", Line: "92", X: 670, Z: 340, Heading: 90, Total: 14, Completed: 4, Pax: 32})
	add("grundorf-demo", "Grundorf", player{Name: "Ari", Vehicle: "MAN NL202", Line: "76", X: 480, Z: 205, Total: 4, Completed: 1, Pax: 9})
	for id, data := range h.layers {
		routes := map[string]string{
			"kowloon-demo":  `[{"line":"8P","name":"Harbour","from":"Garden","to":"Pier","paths":[[[100,430],[480,430],[480,160],[810,160]]],"stops":[{"x":100,"z":430,"name":"Garden"},{"x":480,"z":430,"name":"Harbour Road"},{"x":810,"z":160,"name":"Pier"}]},{"line":"6","from":"Central","to":"Pier","paths":[[[480,550],[480,60]]],"stops":[{"name":"Central","x":480,"z":550},{"name":"Pier","x":480,"z":60}]},{"line":"8A","from":"Market","to":"South","paths":[[[950,160],[100,160]]],"stops":[{"name":"Market","x":950,"z":160},{"name":"South","x":100,"z":160}]},{"line":"13X","from":"Bay","to":"North","paths":[[[810,60],[810,550]]],"stops":[{"name":"Bay","x":810,"z":60},{"name":"North","x":810,"z":550}]},{"line":"21","from":"North","to":"Garden","paths":[[[810,550],[100,550],[100,430]]],"stops":[{"name":"North","x":810,"z":550},{"name":"Garden","x":100,"z":430}]}]`,
			"berlin-demo":   `[{"line":"5","from":"West","to":"North","paths":[[[330,60],[330,550]]],"stops":[{"name":"West","x":330,"z":60},{"name":"North","x":330,"z":550}]},{"line":"92","from":"Centre","to":"East","paths":[[[100,340],[950,340]]],"stops":[{"name":"Centre","x":100,"z":340},{"name":"East","x":950,"z":340}]}]`,
			"grundorf-demo": `[{"line":"76","from":"Station","to":"Hospital","paths":[[[480,60],[480,550]]],"stops":[{"name":"Station","x":480,"z":60},{"name":"Hospital","x":480,"z":550}]}]`,
		}
		h.layers[id] = append(data, routes[id]+"}"...)
	}
}
