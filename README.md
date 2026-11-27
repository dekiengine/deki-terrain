# deki-terrain

> **Experimental.** New and unreleased. The component's properties and the
> shape of the ground may change without a migration path.

Ground made from a few numbers, for the Deki engine: mountains and valleys
worn by water, coloured grass, rock, snow and sand. No height-map files: the
ground is made when the scene loads, and again whenever one of its numbers
changes.

Part of [Deki Engine](https://github.com/dekiengine/deki-engine). Needs
[deki-3d](https://github.com/dekiengine/deki-3d), which draws it, on the GPU
or with its software rasteriser.

## Using it

Add a **Mesh** and a **Terrain** to an object. The Terrain makes the mesh and
the Mesh draws it, so the Mesh's own settings (shading, tint, shadows) apply.
The scene's camera must be Perspective, as for any mesh, and a Light gives the
slopes their shape.

| Property | What it does |
|---|---|
| Seed | Another number, other ground of the same kind. |
| Size | How wide the ground is on each side. |
| Height | From the lowest ground to the highest. |
| Resolution | Heights to a side, made 65, 129, 257 or 513. More is finer ground and takes longer to make. |
| Pixel Error | How far, in pixels, the ground's outline may stray from its finest (below, "Levels of detail"). |
| Mountains | How much of the ground is sharp ranges; the rest is rolling hills. |
| Features | About how many ranges across the ground. |
| Warp | How far the ranges bend and twist. |
| Erosion | How much water wears the ground. 0 leaves it as it rose. |
| Erode Steps | How far each drop of water runs. |
| Snow Line, Shore Line | Of the height, where snow lies above and sand below. 0: none. |
| Grass, Rock, Snow, Sand | The colours. Rock is where the ground is steep. |

Lengths are in the object's own units, so the object's scale sizes it.

Code can ask a Terrain for the height of the ground under a place with
`HeightAt(x, z)`, in the object's own space, to stand trees or a player on it.

## Textures

The ground can be drawn from photos instead of its colours: grass, patches of
bare earth, rock where it is steep, snow above the snow line, and the earth
warmed to sand at the shore.

1. Set **terrain.shader** as the **Shader** of the Mesh beside the Terrain.
   The package ships it (`assets/shaders/terrain.shader`), so it is in the
   asset picker of every project the package is in.
2. Set the Terrain's four **Textures** to images in your project. Tileable
   photos work best; any size and format, 512 a side is plenty.

When the ground is made, the Terrain works out once what the shader would
otherwise work out for every pixel, and gives the shader two images:

- **The ground map** (2048 x 1024, 8 MB): the ground's colour, from the
  photos' average colours, with lighter and yellower patches of grass, earth,
  sand, rock with a ragged edge where it is steep and snow up high, darkened
  in hollows and lightened on ridges; and which way the ground faces, from
  the finest heights. Far off, it is the whole of the ground.
- **The grain** (512 x 512, 1 MB): each photo's light and dark against its
  own average, a channel each. Close by it gives the ground each photo's
  pattern; far off its mipmaps blur it to no change, so the photos' repeats
  never show as a grid.

So a pixel is four reads and a few sums: the ground map twice, the grain
from above, and the grain for rock from the side the slope faces most, so a
cliff is not stretched. The ground is lit by the scene's lights at its
corners, with the strongest light, the sun, worked out again at each pixel
from the map's finer normal. Pieces are drawn nearest first, so the GPU skips
the hills hidden behind nearer ones.

On an Anbernic RG40XX H (Mali-G31, one core) the test scene's ground went
from 169 ms a frame with a shader that worked everything out per pixel to
about 26 ms: 38 frames a second, with room under 30.

`uParams.x` (the Mesh's **Shader Params** X) is how many units one photo spans
on the ground, 6 when 0; `uParams.y` gives more or less bare earth, -1 to 1,
and makes the ground map again when it changes.

Shaders draw on a GPU only; a build for a board without one draws the
ground's colours. Until a Shader and all four Textures are set, the ground
keeps its colours too.

## How the ground is made

The methods terrain tools use:

- **Gradient noise** (Ken Perlin's), several octaves of it, each turned and
  moved so no octave lines up with another or with the axes.
- **Ridged multifractal** (F. Kenton Musgrave's) for the ranges: sharp
  crests, with detail gathered on the ridges and smooth valleys between.
- **Domain warping** (Inigo Quilez's): the ranges are bent by noise of the
  ground itself, so they wind instead of running in rows.
- **Hydraulic erosion** by droplets (Hans Theobald Beyer's method): drops of
  water run downhill, taking soil where they speed up and laying it down where
  they slow, which carves gullies and lays flat valley floors. Its numbers
  are scaled to the ground's slope per cell, so it wears the same at any
  resolution, size and height.

Low ground is spread into wide valleys and only high ground rises steeply.
The noise has only the octaves the grid can show: finer ones would be single
spikes between corners.

Without the terrain shader its colour is in the vertices: rock where it is steep,
snow where it is high, sand at the shore, grass in lighter and darker patches,
every edge broken by noise. Hollows are darker and ridges lighter, from the
ground's curvature, and deep valleys and the feet of slopes see less of the
sky, as terrain tools bake ambient occlusion.

Each cell is split along the diagonal that follows the ground best, so ridges
and gullies are not cut across.

## Levels of detail

The ground is cut into pieces, at most 8 to a side, each 32 or more cells
across. Each piece has every level of detail, from every corner to one cell,
in one index buffer made with the mesh, so a piece changes level by drawing
another range of it: nothing is made or sent to the GPU as the camera moves.

- **Each piece as coarse as it can be.** The ground's error at each level, how
  far it strays above or below the finest, is measured for each piece when the
  mesh is made. As each view is drawn, a piece takes the coarsest level whose
  error covers no more than **Pixel Error** pixels on the screen at its
  distance. Smaller screens and farther ground take coarser levels.
- **No cracks.** Where a fine piece meets a coarse one, the fine one has
  corners the coarse one does not. Each piece hangs a skirt from its edges,
  deeper than any level strays, so no gap shows through.
- **Nothing off the screen.** A piece wholly outside the view is not drawn,
  and for a shadow map one outside the light's view; a shadow's detail follows
  the camera's.
- **Light that does not change with the level.** With the terrain shader, the
  ground is laid from its ground map and the sun lights it from the map's
  normal, made from the finest heights, not from the corners drawn. A coarse
  piece is shaded as the finest is; only its outline differs.

In the editor's 1695 x 830 Play view of the test scene (257 corners to a
side, 147,456 triangles at the finest), 27 of 64 pieces were off the screen,
and the ground drew 78,016 triangles at Pixel Error 3 and 32,268 at 16, with
0.26% of the screen's pixels different from the finest.

## Cost

Made once, when the scene loads or a number changes, on one core:

| Resolution | Corners | Time on a desktop PC |
|---|---|---|
| 129 | 16,641 | 117 ms |
| 257 | 66,049 | 501 ms |
| 513 | 263,169 | 2.2 s |

The heights, the mesh and its levels are kept in external memory (PSRAM on a
board). At 257 the mesh is 2.5 MB of corners and 2.4 MB of indices, and the
textured ground's image 8 MB.

## Tests

`tests/TerrainGeneratorTests.cpp`: the same numbers make the same ground, the
heights span the height asked for, erosion wears it, resolutions round to
one more than a power of two, the mesh is well formed, its ground faces up
and its skirts out, each level is coarser and strays further than the one
before, near pieces are drawn finer than far ones and pieces behind the
camera not at all, and `Sample` agrees with the corners.
`tests/TerrainTexturesTests.cpp`: a photo's grain is its brightness against
its average and its average colour is kept, from any texel format; each
photo's grain lands in its own channel; flat ground is grass, steep ground
rock and high ground snow, coloured by the photos' averages; more bare earth
lays more earth; and the surface is stretched over the map.
