// Indirect surfaces use the high bits of firstInstance for the view's
// albedo slot. Low bits address adjacent records, including cached scenery.
#ifdef OPENBUS_PACKET_BITS
#define packetAddress(index) ((index) & ((1 << OPENBUS_PACKET_BITS) - 1))
#else
#define packetAddress(index) (index)
#endif
layout(std430, binding=0) readonly buffer Packets {
    PacketData packets[];
};
#ifdef OPENBUS_VERTEX
layout(location=4) flat out int packetIndex;
#define params packets[packetAddress(gl_InstanceIndex)]
#else
#extension GL_EXT_nonuniform_qualifier : require
layout(location=4) flat in int packetIndex;
layout(binding=2) uniform sampler2D images[OPENBUS_TEXTURE_SLOTS];
#define params packets[packetAddress(packetIndex)]
#define packetImage(slot) images[nonuniformEXT(params.maps[slot])]
#endif
