# Purpose

Human pose, animation and skinning.

## Ownership

Owns native/passengers/actors/ and its unlisted descendants.

## Local Contracts

Keep pose calculation usable without a graphics context. Validate joint and palette indices.

- Sample pedestrian gait from interpolated travel distance. Use 48 cached phase samples per stride for near and mid-distance figures and 24 for small distant figures. Index pose keys by rig and quantized movement, retaining deterministic least-recently-used eviction with a default 128 MiB geometry budget and 4096-entry ceiling.

- Ticket buyers reach towards the fare counter while targeting the driver camera with a bounded head pose. Include both targets in the cached pose identity.

## Work Guidance

## Verification

- `ctest --preset desktop -R "actors|actor-controls|actor-shader"`

## Child DOX Index

None.
