# Changelog

Notable changes to `deki-terrain`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Changed
- Code moved off C idioms, with no change in behaviour: `[[maybe_unused]]` in
  place of `(void)x`, `()` in place of `(void)` in parameter lists,
  `std::unique_ptr` in place of `delete` on each error path.

## 0.50.0

### Added
- **The ground, on what stands in it.** `GroundCoat` gives the material the
  ground is drawn with, the Mesh's shader and values on it, as a coat to
  lay over a model's foot, and `CoatCorner` what a corner of that foot
  needs to be drawn as the ground under it: its uv, colour and layers,
  and how far over the ground it is. terrain.shader shows as much of the
  ground there as the corner's alpha says, its edge broken up by the
  ground's own photo, so the ground ends on the model in its texture's
  shapes. The foot is lit as the model it lies on, not as the ground
  under it, and the photos follow the model's surface up from where it
  meets the ground, so they are not drawn out in streaks on a steep
  side. deki-placement's Ground Blend and
  a kind's Blend use them; the ground itself is drawn as before.
- **A layer's height, in its photo's alpha.** The relief (Detail High) is
  lit from it: the height here against a step towards the sun, so a
  stone's lit side follows the sun through the day. It was lit from the
  photo's brightness, which took a shadow painted into a photo for a hole.
  A photo without an alpha is drawn as before. Where two copies of a photo
  meet, the higher one shows first. Baked terrains are baked again (asset
  version 12).
- **The ground's photos reach across the valley.** They ended 140 m away,
  fading from 40 m, and a far hill was flat colour. Now from 40 m on a
  photo is laid 6 times larger, on all the ground by 110 m, so its
  brushwork still shows where it would have blurred to its average, and
  the photos are drawn to 400 m. The Mesh's Shader Params Y sets how far,
  in metres. A pixel still reads one photo; the relief is read only near,
  where the photo is fine.
- **Relief Distance, a project setting** (the Terrain section): how far
  from the camera a High terrain's relief is drawn, in metres, in steps
  of 3 up to 39. Its bumps fade out towards there and the ground past it
  is drawn as Medium, so a device that cannot afford the relief on all
  the ground keeps it where it shows most, with its own value. 0, the
  default, draws it as before. `GroundVariant` is the shader variant a
  terrain is drawn with.
- **Photos and Relief, project settings** (the Terrain section): each
  turns one part of the ground's look off for every terrain, whatever its
  Detail. Relief off draws a High terrain as Medium, one image read less
  for every pixel of ground; Photos off draws every terrain as Low. A
  device that cannot afford a part has its own value
  (`platforms/<id>/settings/packages/deki-terrain/terrain.json`), and the
  scenes stay as they were made.
- **Mountain Shadows**, on the Terrain: mountains cast their shadows on
  the ground at any distance, from a horizon map baked with the terrain
  (how high the ground rises round each place, four ways), for one more
  read a pixel. The light can move.
- **Gullies**, in the Terrain editor: slopes worn by water in the shape
  map, finer than the mesh, 0 to 2. `ErodeHeights` wears any heights the
  same at any resolution, size and height.
- **Shore Width**, in the Terrain editor: how far above the shore line
  sand fades out.
- **The ground's photos no longer show their repeats in rows.**
  terrain.shader splits the ground into wavy patches about 12 m across,
  each with the photo mirrored and shifted its own way, blended into the
  next at their edge with the lighter copy taking over first, so the edge
  keeps the photo's contrast. A pixel reads one copy away from a patch's
  edge and two at it. The Mesh's Shader Params Z sets the patches' size in
  metres (0: 12); below 0 turns it off. On a Mali-G31 the one-layer path
  goes from 22 to 30 arithmetic cycles a pixel (Arm's offline compiler).
  The blend takes the last 15% of a patch, and the relief (Detail High)
  there is the one of the copy that shows most, for one read rather than
  two. The relief is read only where the photo is fine enough to have any
  (below mip level 4): far off, or at a shallow angle, the step towards the
  light stays inside one texel. On the RG40XX H the ground alone went from
  19.2 to 17.5 million GPU cycles a frame, with the same picture.
- **Reflection, on the Water**: Mirror (as before, the scene drawn once more
  for it), Screen, Probe, or Off. Probe reads deki-3d's reflection probe:
  the scene round the water, drawn small now and then, for one read a
  pixel; the cheapest that still shows the hills and trees. Screen reads what it reflects from the frame
  already drawn (`LastFrameAt`), as most games do, so nothing is drawn
  twice: the hills, the far shore and the trees on it come out right, and
  the sky's colour stands in for what is off the screen. It replaces Mirror
  Scene: a scene that had it off needs Reflection set to Off. On the RG40XX
  H the lake valley's mirror image cost as much as 24 ms a frame. Screen
  follows the mirrored line of sight in steps against the frame's depth,
  as games do, so what it reflects sits where it should from any height,
  and what stands between the eye and the water is not reflected; where it
  meets nothing it takes what is far off, and the sky's colour off the top.
  Four steps, and none where the water mirrors little (looking down at it
  near the eye): standing over the lake on the RG40XX H went from 19 to 29
  fps.
- **Off looks like a lake**: with Reflection Off the water shows a sky
  painted from the light's colours, pale at the horizon and deeper
  overhead, warmer towards the sun, a darker band of the land under the
  far shore whose edge the ripples bend, and more of its own deep colour.
  Nothing more is drawn for it, so it costs what Off cost before.
- **Style, on the Water**: Natural (as it was, and the default) or
  Stylized, a painted look: a soft fade of colour from a pale turquoise
  shore to the deep, the bed showing only in the first, a softer mirror,
  white streaks along the ripples, sharp sparkles, and a solid line of foam
  at the shore with a thinner one lapping outside it. The same image reads
  as Natural, so the same cost.

- **Shadows, on the Water**: the shade of clouds and the shadows of hills
  and trees now darken its own colour and foam, and no sun glints in them;
  what it mirrors keeps its own light. On by default; off spares the
  shadow reads, about a third of its cost on the RG40XX H as measured
  before.

### Fixed
- **The day runs fast without the frame rate falling as far**: with
  Mountain Shadows on, the ground is left out of the sun's far shadow map
  (deki-3d), as the mountains' own shadows darken it that far already. The
  ground was most of what that map drew each time the sun moved: on the
  RG40XX H, with the walk camera's fast day, 20 fps became 24.
- **No sun in the water behind a hill**: the sun's glint showed where the
  mirrored line of sight met the sun even when the mirror showed a hill
  there. It now shows only where the mirror shows the sky.

### Changed
- **The see-through water is only as wide as the shore**: the film at the
  water's edge, laid over the ground, costs the ground under it as well,
  and it took whole cells of the sheet, 15.6 m across over a 240 m
  Terrain, so a lake's whole bed was drawn twice. Over the ground the
  sheet's cells are now fine (`WaterGridLines`, at most 128 a side, about
  2 m) and grow twice as wide at a time off it, and the film goes 18 cm
  deep, not 30. At the shore on the RG40XX H, 23 to 28 fps.
- **Each water draws only its own reflection**: what it reflects (Mirror,
  Screen, Probe or Off) is written into its programs with the part
  (`uVariant`, deki-3d's `Material3D::shaderVariant`), not handed in as
  `uParams.z`, which now says only whether it is Stylized. A program used
  to carry every reflection's code, the Screen reflection's steps too, and
  a small GPU sized it for the worst: on a Mali-G31 the water needed 63
  registers, ran half the threads and spilled. With no reflection a part
  now needs 32 and runs them all, at 17 to 25 cycles a pixel.
- **The ground and water shaders in 16 bits**: colours, light, normals and
  the layers' weights are `half`, positions and distances `float`. On a
  Mali-G31 (malioc) the ground's pixel went from 91.5 to 85 cycles and no
  longer spills registers (40 bytes); the water's from 105.5 to 103, and
  spills 4 bytes, not 24. A layer is drawn alone above 99% of the ground
  (it was 99.9%: in 16 bits a whole weight can come out a little under 1).
- **The ground is drawn after what stands on it** (deki-3d's ground meshes),
  so its pixels hidden by grass and trees are not shaded.
- **Each layer's photo on the ground again**: the terrain hands the shader
  every layer's photo, as it is, in one array (`uTextureArray`, 512 x 512 a
  layer, against the photo's own average colour), and terrain.shader draws
  them. Laid end to end by their shares, the layers are read over a small
  window round a smooth noise baked into the shape map's alpha (the layer
  pick), each weighing as much of the window as it covers: one photo away
  from an edge, the layers either side blended across it, and layers meet
  along a wavy edge. Nothing jumps, so no edge is hard. The relief (Detail
  High) is each layer's own, blended the same way; the blended photo
  against one layer's read a step away showed a bright band along every
  edge. The mip level is worked out once, outside any branch. With Detail
  Low, or past 140 m, it reads none. Where one layer fills the window, as
  over most of the ground, it reads that layer at once. On the RG40XX H in
  the lake valley's start view, frames come 38 to 39.5 ms apart on average
  with Detail High and 37.5 with Medium, against 33.2 with Low (held at 30
  a second); the ground's draws take 22 ms of GPU time at High, 20.5 at
  Medium and 16 at Low. Baked terrains are made again (format 10).
- **Layers on the corners, no grain baked**: each corner of the mesh
  carries its layers, a byte each (deki-3d's `VertexPNTCD`, a shader's
  `f.data0` and `f.data1`), and the colour they mix to. The terrain bakes
  no photo's detail: no grain, no layer index, no grain array, and no
  Height Blend, which read the photos. What a layer looks like close by is
  the Mesh's shader's. The ground map is now the shape map (1024 a side):
  the normal and the crags' hollows, so the light stays the same at any
  level of detail. Up to eight layers, where it was 64; a source with more
  is not read. Bake Grain and Height Blend are gone from the Inspector and
  `terrain_create`. terrain.shader draws the corners' colour lit by the
  shape map, with Shader Texture 3 as an optional detail texture over every
  layer (Detail Medium and High). The lake valley's baked file loses the
  grain array, the index and half the map. Baked terrains are made again
  (format 9). The squares where layers met (a texel of the index read
  texel by texel) are gone with the index.
- **Detail, on the Terrain**: how much of the ground's fine detail its
  shader draws. Low: the ground map's colour and light alone. Medium (as
  it was, and the default): the layers' grain too. High: the grain's
  relief as well, its height here against a step towards the strongest
  light, so the ground's bumps catch the sun as bump mapping has them,
  for one more read of the grain. Each step is in the program only when
  chosen (deki-3d's `uVariant`). High costs the RG40XX H about 0.8 M GPU
  cycles a frame with the ground over half the screen.
- **Ground that is not one colour, and rock that looks like rock**: the
  ground map has patches, lighter and darker tens of metres across and
  drier or lusher in wider ones, as a meadow or a beach has; and steep
  ground has crags: ledges that follow the rock's beds, bent and broken
  by noise, with lumps and gullies down the face, in the map's finer
  normal (so the light picks them out) and in its colour. A terrain's
  **Patches** and **Crags** set how strong each is (0 to 2; 1 by
  default, 0 as before). Both are baked into the map, so drawing them
  costs nothing. Baked terrains are made again (format 7).
- **Ripples that look like ripples**: the water's ripple image is wind
  ripples of every size, sharp along their crests, not a few round sine
  waves, so a mirror image breaks into small streaks and the sun's glint
  into glitter, where both bent in slow curls. The light on the bed is a
  soft net (cells' edges, the less of two readings), not curling lines.
  The image is 128 texels a side (64 KB); nothing more is read to draw it.
- **A ground photo's repeat no longer shows**: its grain is each texel
  against the brightness round it, not against the whole photo's, so the
  photo's lighter and darker patches, which is what showed it laid side by
  side over a field, are left out. Nothing more is read to draw it. Baked
  terrains are made again (format 6).
- **Water has more to look at**: the light the ripples gather moves over
  the bed in bright lines, a breeze's patches show darker among the smooth
  water, and the ripples draw themselves on open water. All from the
  images it read already: about 0.1 M GPU cycles a frame on the RG40XX H.
- **No snow on the wet shore**: none lies on the ground the water laps,
  nor under the water.
- **The shore's sand is wet from the water line down**: the ground is
  darker there and under the water, where the water draws its bed as
  dark, and lighter up the beach; it was a dark stripe with brighter sand
  under the water past it. The foam along the edge is wider as the water
  runs up the beach.
- **Water costs much less to draw, and runs into the ground at its
  edge**: it draws the bed under it itself, from the Terrain's ground map,
  and is solid, so a GPU need not draw the ground there; only a film at the
  very edge (the last 30 cm of depth) is laid over the ground, and fades
  into it. The wide band of foam is a faint thin line. No shadow falls on
  the water (what it mirrors hides one), and its three parts, the film, the
  shallows and the deep, each have a program with only their own code
  (deki-3d's `uVariant`). The bed is lost to sight at three times Clear
  Depth, not 4.6. With a lake filling the screen the RG40XX H went from 37
  frames a second to 50 in the shallows and 60 over open water.
- **Water mirrors the scene from any angle**: it reads the scene's mirror
  image (deki-3d's `MirrorAt`), drawn for it before each frame at half the
  frame's size, in place of the frame before. Looking down at it, the
  hills' tops and the sky are in it though they are off the screen.
  **Mirror Distance** is now the switch **Mirror Scene**. The terrain
  draws into the image with its colour and the shading model's light
  alone. About 1.3 M GPU cycles a frame on the RG40XX H.
- **A shore that reads as one**: the ground is wet along the water line
  (the terrain's shader darkens a band of it from deki-3d's `uWaterLevel`,
  fading out up the beach and down into the water), the water's edge laps
  up the beach and draws back with a broken line of foam, and the water
  mirrors from 25 cm deep, not 60.
- **Water costs less**: the bed's colour and the water's depth are one
  image, so the shallows read one image less. Standing in the shallows
  with the lake across the screen, the RG40XX H holds a steady 30 frames a
  second with its GPU clock at its lowest (about 12 M cycles of the 21.6 M
  a frame has there), mirror image and glint included.
- **No skirts under the ground**: pieces no longer hang a wall below their
  edges to hide cracks. A line between two pieces is drawn from the same
  corners at every level, one in four (`kEdgeStep`), so the pieces meet
  exactly at any pair of levels. The ground's underside is clean and its
  bounds are the ground's own. A piece with a hole keeps every corner of
  its sides.
- **Large grounds draw fast on a small GPU**: a baked terrain's pieces each
  own their corners, a coarser level's first (`PackTerrainMesh`). A GPU
  works on every vertex between the lowest and highest a draw names; drawn
  from one grid, each piece cost rows of the whole ground. A 513 ground
  2 km across went from 6 frames a second with GPU faults to 60 on the
  RG40XX H. Baked terrains are made again (format 5).
- **Sharper ground at a shallow angle**: `terrain.shader` reads the grain
  most of a mip level finer, so it no longer blurs away towards the middle
  distance on a GPU without anisotropic filtering. No cost measured on the
  RG40XX H.
- **Snow on the ground**: where the scene's weather has snow lying
  (deki-3d's `SnowOn`), `terrain.shader` settles it by the ground map's
  finer normal and each layer's grain, so its edge follows the ground and
  not the mesh.
- `terrain.shader` no longer makes the map's normal unit again (it is
  already): about a tenth less GPU time for the ground on the RG40XX H.
- The finer ground's light from the sun is held back under cloud shade too
  (`f.clouds`, or `f.shadow` when the sun casts shadows).
- Pieces at the same distance are drawn in the same order every frame, so
  the sun's shadow map can be kept from one frame to the next.
- **`terrain.shader` is lighter on a small GPU.** A steep layer is laid from
  the side chosen by the mesh's normal, and past four layers one grain is
  read, the one the bake picks for each texel (the strongest or the next,
  dithered where they blend, in the layer index's alpha). Fewer registers:
  with deki-3d's shadow change, about 10% of a frame on the Anbernic RG40XX H.

### Added
- **Brushes from other packages**: a package adds its brush to the
  Terrain's Brushes row (`editor/TerrainBrush.h`). The Terrain finds the
  ground under the mouse and draws the ring; the brush is told where each
  dab lands, with Brush Size, Strength and Shift, and does the rest. For
  what stands on the ground: objects, grass, paths.
- **`Size()` and `SquaresAcross()`** on the Terrain, so what stands on
  the ground can be kept in the squares the ground is drawn in.
- **Asking the ground**: a Terrain tells what lies at a place, so grass,
  rocks, trees or a game's own code can live in any package and stand on
  it: `NormalAt`, `ColourAt` and `LayersAt` beside `HeightAt`, and
  `Revision`, which changes whenever the ground does. They read what is
  already baked for drawing (a compressed ground map a block at a time),
  so they add nothing to a build.
- **Masks**: up to 16 named masks painted on a terrain for others to
  read (`FindMask`, `MaskAt`): where grass grows, where nothing is to
  stand. The Inspector's Masks section adds and removes them, the Mask
  brush paints them (shown in pink while it is out), and one with nothing
  painted on it is not baked. Baked terrains are made again (format 8);
  `.terrain` files from before read as they were.
- **`terrain_mask` and `terrain_at` tools**: paint a mask from the
  command line or an agent, and read what lies at a place as a game does.
  `terrain_create` takes `masks`.
- **Water has a shore**: over the scene's Terrain a Water knows how deep it
  is. The ground shows through the shallows (**Clear Depth**: how deep the
  eye sees), the water goes from clear and pale to its own colour in the
  deep, and foam laps along the waterline. It is laid over the ground, which
  deki-3d draws first wherever the two are in the hierarchy.
- **Ripples that do not repeat, for less**: the water's ripples are an image
  it makes once, read at two sizes, one turned and bent by the other, in
  place of a dozen sines a pixel. No row of them repeats, a breeze ruffles
  the lake in patches, and far ripples even out by themselves.
- **Water costs the GPU only where there is water**: the sheet has no
  triangles over ground that stands above it, and is solid in the deep, so
  the bed under it is not drawn; only near the shore is it laid over the
  ground. About 1.6 M GPU cycles a frame for the lake on the RG40XX H.
- The water's mirror is steadier and stronger: ripples draw the image out
  towards the eye rather than scattering it, it holds to the screen's sides,
  and at a grazing angle nearly all of the water is mirror.
- **Water mirrors the scene**: the hills, trees and clouds round a Water
  show in it, not the sky's colour alone. It mirrors the frame before
  (deki-3d's `LastFrameAt`), so nothing is drawn twice: about 0.2 M GPU
  cycles a frame on the RG40XX H. **Mirror Distance** says how far what it
  mirrors is taken to be; 0 turns it off.
- **Wear Peaks**: wears needle peaks and knife ridges down, which noise
  and rough heightmaps make and mountains do not have. No summit stays
  steeper than **Steepest Peak** (degrees), nor sharper at its very top
  than a dome of **Sharpest Peak** (a radius). Peaks keep their points and
  ridges; ground no steeper is left as it is and nothing is raised. In a
  terrain's Ground section (undoable), as `peakSlope` and `peakRadius` in
  the `terrain_create` tool, and on a terrain already made with the
  `terrain_wear_peaks` tool. `WearPeaks` in `TerrainGenerator.h`.
- **Water**: a level sheet of water for a lake, a pond or the sea, beside a
  Mesh. It mirrors the sky more the lower the eye looks across it, shows its
  own colour looking down, ripples and glints towards the sun, and takes the
  scene's light, shadows, cloud shade and haze (`shaders/water.shader`).
  Size, Color, Ripples and Ripple Size.
- **Height Blend** (a terrain's Layers, 0 to 1): where layers meet, the one
  whose photo stands higher wins, so rock breaks out of grass along a
  ragged, natural edge rather than a fade. Baked into the ground map and the
  layers' index, so it costs nothing to draw. `create_terrain` takes
  `heightBlend` and `photoSpan`.
- **Profiling scopes** for picking the pieces' levels of detail and the
  textures, shown in the editor Profiler's Timeline.
- **Made in the editor, baked for the game.** A `.terrain` file holds the
  heights, holes, layers and painted weights; the Terrain's Inspector edits
  it (New terrain, Ground, Layers, Generator, Paint By Rules), each change an
  Undo step, and the editor bakes it into the asset cache and per target at
  export. A game only loads it: nothing is made when a scene starts. A bake
  from an older version of the package is baked again when it is rebuilt.
- **Layers, not grass, earth, rock and snow.** Up to 64, each a photo. Every
  layer's colour reaches the ground map; the first four are the base, their
  shares in its spare channels and their grain one image. Past four, an
  index of each spot's two strongest layers and an array of every layer's
  grain: one read more a pixel, whatever the number.
- **Any shader.** The terrain hands a shader the ground map, the grain and
  four textures of its own (documented in the README); terrain.shader is one
  way to draw it, its side-projected layers chosen by `uParams.y`.
- **Holes**, cut from the mesh, keeping their shape at every level of detail
  with no crack beside them, their edges cut as painted by an alpha test on
  only the pieces that hold one.
- **`terrain_create`**, a tool that makes a `.terrain` file.
- **Brushes.** Raise and lower, Smooth, Flatten, Paint a layer and cut Holes,
  in the Scene view's 3D view, each stroke one step of Undo, the ground drawn
  as it changes and baked when the stroke ends.
- **Skirts only as deep as needed**: as far as the two pieces beside each
  corner can stray between them, and none where the ground is all hole.
- **Heightmaps.** Import Heightmap, and `terrain_create`'s `heightmap`, take the heights
  from a greyscale image; a 16-bit PNG keeps its 65,536 levels.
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
- **The ground in a map.** With the terrain shader, the ground's colour,
  where the grass, earth, rock and snow lie, its shade and which way it
  faces are worked out once into a map of its finest heights, so it looks
  the same at every level of detail and a pixel costs a few reads.
- **Resolution up to 513**, made one more than a power of two; 257 by default.
- **Textures.** Four photos (grass, earth, rock, snow) on the Terrain and
  `assets/shaders/terrain.shader` on its Mesh draw the ground from photos, blended by
  slope, height and patches, with no visible tiling near or far: the
  photos' average colours in the ground map, their grain close by. The sun
  lights each pixel from the map's normal. About 26 ms a frame on a
  one-core Mali-G31 (Anbernic RG40XX H).
- **Nearest pieces first.** Pieces are drawn in order of distance, so a GPU
  skips the ground hidden behind nearer hills.
