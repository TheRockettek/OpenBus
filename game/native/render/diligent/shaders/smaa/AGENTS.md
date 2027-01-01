# Purpose

Pinned MIT-licensed SMAA 1x reference implementation and lookup tables.

## Ownership

Owns unmodified SMAA.hlsl, AreaTex.h, SearchTex.h and LICENSE.txt from https://github.com/iryoku/smaa at commit 71c806a838bdd7d517df19192a20f0c61b3ca29d.

## Local Contracts

Keep the upstream source and texture bytes unchanged. Adapt GLSL stages in the parent directory. Upload the area table as RG8 and search table as R8 in linear colour space.

## Work Guidance

## Verification

The display and display-direct tests exercise SMAA and exact Vanilla restoration.

## Child DOX Index

None.
