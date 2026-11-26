# Changelog

Notable changes to `deki-terrain`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Added
- **Terrain.** A component that makes ground from a few numbers and gives it
  to the Mesh on the same object to draw: ridged ranges bent by domain
  warping over rolling hills, worn by droplet erosion.
- **Colour in the vertices.** Grass, rock on steep ground, snow up high, sand
  at the shore, darker hollows and lighter ridges. No texture needed.
- **`HeightAt(x, z)`.** The height of the ground under a place, for standing
  things on it.
- **Levels of detail.** The ground is drawn in pieces, each as coarse as
  **Pixel Error** allows at its distance, none off the screen, with skirts so
  pieces at different levels leave no cracks. All levels are made once, in
  one index buffer.
- **The surface in an image.** With the terrain shader, the ground's normals,
  shade and snow come from an image of its finest heights, so it is lit the
  same at every level of detail.
- **Resolution up to 513**, made one more than a power of two; 257 by default.
- **Textures.** Four photos (grass, earth, rock, snow) on the Terrain and
  `assets/shaders/terrain.shader` on its Mesh draw the ground from photos, blended by
  slope, height and patches, lit per pixel, with no visible tiling near or far.
