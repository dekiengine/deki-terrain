# deki-terrain

> **Experimental.** New and unreleased. The file formats may change without a
> migration path.

Ground for the Deki engine, made in the editor: heights from a generator
(mountains and valleys worn by water) or a heightmap, holes into caves, and
up to eight layers painted over it, carried by its corners. The editor bakes
it, so a game only loads it: nothing is made when a scene starts. What the
layers look like is the Mesh's shader's.

Part of [Deki Engine](https://github.com/dekiengine/deki-engine). Needs
[deki-3d](https://github.com/dekiengine/deki-3d), which draws it, on the GPU
or with its software rasteriser.

## Using it

Add a **Mesh** and a **Terrain** to an object and press **New terrain** in
the Terrain's Inspector. That makes a `.terrain` file in `assets/terrains`,
generated ground with its layers laid by rules, and sets it as the Terrain's
**Terrain**. The Mesh draws it, so the Mesh's own settings (shading, tint,
shadows, shader) apply. The scene's camera must be Perspective, as for any
mesh, and a Light gives the slopes their shape.

The Inspector edits the file, each change one step of Undo:

| Section | What it does |
|---|---|
| Brushes | **Raise** (Shift lowers), **Smooth**, **Flatten** (to a Level; Ctrl and click picks the ground's), **Paint** (a layer over the others), **Holes** (Shift fills) and **Mask** (a mask, shown in pink; Shift rubs out), with Brush Size and Strength. Drag over the ground in the Scene view's 3D view; the ring shows where. Each stroke is one step of Undo. While it lasts the ground is drawn from its corners' colours; it is baked when the stroke ends. |
| Ground | Size, Height and Resolution (65, 129, 257 or 513 heights a side), with **Apply**. A new resolution is read from the old heights. **Import Heightmap** takes the heights from a greyscale image in the project: black the lowest ground, white the highest, the image's top the ground's -Z edge. A 16-bit PNG keeps its 65,536 levels, so slopes stay smooth; 8-bit images (PNG, JPG, TGA, BMP) have 256. **Wear Peaks** wears needle peaks and knife ridges down, as mountains have none: no summit stays steeper than **Steepest Peak** (degrees; 60 takes only the needles, 50 wears the range down more) nor sharper at its top than a dome of **Sharpest Peak** (a radius). Peaks keep their points and ridges, and gentler ground stays as it is. |
| Layers | Up to eight layers, each drawn with its photo (a texture in the project): pick one, **Add Layer**, **Remove**. Patches and Crags ("Patches and Crags", below). |
| Masks | The masks, each under a name: type one and **Add Mask**, or **Remove**. Paint them with the Mask brush ("Asking the ground", below). |
| Generator | Seed, Mountains, Features, Warp, Erosion and Erosion Steps; **Generate** replaces the heights. |
| Paint By Rules | Lays the layers by the lie of the ground: a ground layer, patches of earth, rock where it is steep, snow above the Snow Line, sand below the Shore Line. Each says its layer (-1: none); **Paint** replaces the weights. |
| Shader | Up to four textures of your own for the Mesh's shader. |

**Pixel Error** says how far, in pixels, the ground's outline may stray from
its finest (below, "Levels of detail").

Lengths are in the object's own units, so the object's scale sizes it.
Code can ask a Terrain what lies at a place ("Asking the ground", below), to
stand trees or a player on it.

The `terrain_create` tool makes a `.terrain` file from the command line or an
AI agent: resolution, size, height, the layers' photos, the generator's and
the rules' numbers; `peakSlope` and `peakRadius` wear its summits. The
`terrain_wear_peaks` tool wears the summits of a terrain already made.
`terrain_mask` paints a mask, a disc or the whole ground, and `terrain_at`
tells what lies at a place as a game reads it.

## Asking the ground

The Terrain draws ground and nothing on it. Grass, rocks, trees, a player:
whatever stands or grows on the ground is another component's, in this
package or any other, and it asks the Terrain what lies where. Every
question takes a place in the object's own space, (0, 0) the ground's
middle; a place off the ground is read at its edge.

| Ask | It tells |
|---|---|
| `HeightAt(x, z)` | The ground's height there. |
| `NormalAt(x, z)` | Which way it faces, a unit long: its `y` is 1 on the level and less the steeper it is. |
| `ColourAt(x, z, rgb)` | Its colour as drawn before the scene's light, 0 to 1 a channel: the layers mixed, with the patches. |
| `LayersAt(x, z, shares, count)` | How much of each layer lies there: shares adding up to 1. |
| `FindMask(name)` | A mask's number by its name; -1 for none. |
| `MaskAt(mask, x, z)` | How much of that mask is painted there, 0 to 1; 0 for mask -1. |
| `Revision()` | A number that changes whenever the ground does. What was made from the ground is made again then. |
| `Size()` | How long the ground's side is: it lies from `-Size() / 2` to `Size() / 2` along x and z. |
| `SquaresAcross()` | How many squares the ground is drawn in to a side ("Levels of detail", below). What stands on the ground is best kept in the same squares, or whole pieces of them, a batch each. |

```cpp
TerrainComponent* ground = ...;  // the scene's Terrain
const int32_t grass = ground->FindMask("grass");
if (ground->MaskAt(grass, x, z) > 0.5f && ground->NormalAt(x, z).y > 0.8f)
{
    // Grass grows here: at ground->HeightAt(x, z), in ground->ColourAt's colour.
}
```

A **mask** is something painted on the ground for others to read: where
grass grows, where nothing is to stand, where a path runs. The terrain keeps
it under its name and does not read it; what it means is its reader's. Add
one under Masks and paint it with the Mask brush. A terrain has up to 16,
each a byte a texel at the weights' size (512 a side: 256 KB in a build). A
mask with nothing painted on it is not baked: it adds nothing to a build and
reads as 0 everywhere.

The questions read the heights and each corner's paint, kept row by row
beside the mesh (12 bytes a corner: 3 MB at 513 corners a side). Each is a
few sums between the four corners round the place. They are for making
things (grass grown round the camera, a rock set down), not for every pixel
of every frame.

After a stroke of a brush the whole terrain is baked again and `Revision`
changes; there is no telling which part changed.

What stands in the ground can have its foot drawn as the ground, so it grows
out of it instead of ending in a line. `GroundCoat(material)` gives the
material the ground is drawn with as it is this frame, the Mesh's shader and
values on it, as a coat to lay over the foot's triangles (deki-3d's
`Material3D::coat`, `ProvideLaidOver`); `CoatCorner(x, z, above, corner)`
fills a corner of them with the ground's uv, colour and layers there, and
how far over the ground it is. The corner's alpha is how much of the ground
shows: terrain.shader draws its edge sharper than that, moved by the
ground's own photo. The foot keeps the model's light, from its corners'
normals: on a rock's dark side the ground on it is dark too. And the photos
are laid along the model's surface from where it meets the ground, the
ground folded up it, so a steep side has them at their own size and not
drawn out in streaks. deki-placement's Ground Blend
does all of it for a model, and a kind's Blend for objects laid with its
brush.

### A brush of your own

A package that paints what stands on the ground adds its brush to the
Terrain's Brushes row (`editor/TerrainBrush.h`): its button shows after the
Terrain's own, the Terrain finds the ground under the mouse and draws the
ring, and the brush is told where each dab lands, with Brush Size, Strength
and Shift. What a dab does, and where that is kept, is the brush's own.

```cpp
class MyBrush : public DekiEditor::TerrainBrush
{
public:
    const char* Name() const override { return "Fences"; }
    void DrawSettings(const DekiEditor::TerrainGround& ground) override;  // under Brush Size and Strength
    void BeginStroke(const DekiEditor::TerrainGround& ground) override;
    void Dab(const DekiEditor::TerrainGround& ground, const DekiEditor::TerrainDab& dab) override;
    void EndStroke(const DekiEditor::TerrainGround& ground) override;
};
static MyBrush s_Brush;
static DekiEditor::TerrainBrushRegistrar s_Registrar(&s_Brush);
```

[deki-placement](https://github.com/dekiengine/deki-placement)'s Place brush is
one: it lays a project's models on the ground.

## Layers

A terrain has up to eight layers, painted with the Paint brush or laid by
rules. Each corner of the mesh carries how much of each lies there, a byte a
layer (deki-3d's `VertexPNTCD`), and the colour they mix to, from each
layer's photo's average, with the ground's patches and shade. Between
corners the GPU blends them, so the paint is as fine as the corners: 3.9 m
on a 2 km terrain of 513 corners a side. Edges sharper than that, a path or
a road, are best drawn as meshes of their own laid on the ground.

Each layer's photo goes to the shader too, as it is, in one array: a
512 x 512 image a layer, against the photo's own average colour. How it
draws them is the shader's.

A photo's alpha is the layer's **height**: black its lowest, white its
highest. The relief (Detail High) is lit from it, so a stone's lit side
follows the sun. Paint such a photo with no light in it, no cast shadows
and no lit sides: the ground lights it. A photo without an alpha, or with
one that is the same all over, has its brightness taken as its height,
which is right for a photo with no light of its own in it and wrong for
one with shadows painted in, as a shadow then reads as a hole.

## Drawing it

The terrain bakes data; the Mesh's **Shader** decides the look.
`assets/shaders/terrain.shader` (the package ships it, so it is in the asset
picker of every project the package is in) is one way to draw it, and any
other shader can draw a terrain from what it is given:

| Input | What it holds |
|---|---|
| `f.data0`, `f.data1` | Each corner's layers, a share each adding up to 1, blended between the corners: layer 0 in `f.data0.x`, layer 3 in `f.data0.w`, layer 4 in `f.data1.x`, up to layer 7. Draw each by its share as you like: a texture of its own, a colour of its own. |
| `f.albedo` | The colour the corners' layers mix to, with the ground's patches and shade (the vertex colour: what a build without a GPU draws). |
| `uTexture1` | The shape map (1024 x 1024): which way the ground faces, its normal's x and z as 0 to 1 (rg), how much its crags' hollows darken it, over 1.25 (b), and the layer pick (a): smooth noise in blobs a few metres across, each value as common as any other, to choose one layer by where several lie. Texel i of a side is at i / 1023 of the ground, as a corner's u is. Made from the finest heights, so the ground is lit the same at any level of detail. |
| `uTextureArray` | Each layer's photo, an image a layer by its number (512 x 512, uncompressed, mipmapped), against the photo's own average colour, halved: 0.5 where it is its average. Twice it times `f.albedo` is the photo with the ground's patches and shade. Its alpha is the layer's height, 0 its lowest. `uTextures` bit 6 says it is there: a terrain whose layers have no photos has none. |
| `uTexture3` to `uTexture6` | The Terrain's own Shader textures. |

terrain.shader draws the corners' colour, lit by the scene's lights at its
corners with the strongest light, the sun, worked out again at each pixel
from the shape map's normal. With Detail above Low it draws each layer's
photo where it lies. Laid end to end by their shares, the layers are read
over a small window round the shape map's layer pick, each weighing as much
of the window as it covers: one read away from an edge between layers, the
layers either side blended across it, and layers meet along a wavy edge
that nowhere jumps. Their colours blend smoothly as the corners have them. Far off a photo is
finer than the pixels and would blur to its average, so from 40 m on it is
laid 6 times larger, on all the ground by 110 m: its brushwork is still
there to see on a hill across the valley. The two sizes meet along wavy
edges, as layers do, and a pixel still reads one photo. Past `uParams.y`
metres (the Mesh's **Shader Params** Y, 400 when 0) it reads none, fading
to the corners' colours over the last 40% of that. `uParams.x` (Shader
Params X) is how many units a photo spans on the ground, 6 when 0. So a
photo's repeats do not line up in rows from afar, the ground is split into
wavy patches, each with the photo mirrored and shifted its own way, blended
into the next at their edge: `uParams.z` is how far across the patches are,
in metres, 12 when 0; below 0 the photo repeats as it is. Snow
settles on it as the scene's weather says, and it is wet where the scene's
water laps it.

Pieces are drawn nearest first, so the GPU skips the hills hidden behind
nearer ones. On an Anbernic RG40XX H (Mali-G31, one core) the test scene's
ground holds 60 frames a second.

Shaders draw on a GPU only; a build for a board without one draws the
vertices' colours.

## Holes

The Holes brush paints a mask the size of the weights. The bake cuts the
cells a hole covers wholly out of the mesh, at every level of detail: where a
coarser cell holds part of a hole it is drawn with the finest cells there,
so the hole keeps its shape from any distance; a whole cell beside one
takes its corners too, as a fan from its middle, so no crack opens between
them. The cells along a hole's
edge are cut finer, as painted, by an alpha test: the pieces holding part of a
hole draw with a second material whose texture is the mask (ALPHA8, 0 where
the ground is open), after every other piece, so the rest of the ground keeps
the GPU skipping what it hides. Nothing hangs below the ground, so a way
into a cave is clear.

## Baking

The editor bakes a `.terrain` into what a game loads: into the asset cache
for its own views, and again for each target a build exports. The layers'
photos are part of what it is baked from, so changing one bakes it again. A
game reads the baked file (`TerrainAsset.h`): the mesh with all its levels
and its paint, the heights, each corner's paint again and the shape map.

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

Its shade is baked with it: hollows are darker and ridges lighter, from the
ground's curvature, and deep valleys and the feet of slopes see less of the
sky, as terrain tools bake ambient occlusion. The rules lay the layers with
every edge broken by noise.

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
- **No cracks.** A line between two pieces is drawn from the same corners at
  every level: one corner in four, the line straight between them. A coarser
  level's cells fan out to those corners and a finer level's are drawn in
  strips along the line, so two pieces meet corner for corner whatever level
  each is drawn at, with nothing hanging below the ground to hide a gap. A
  piece with a hole keeps every corner of its sides. Along those lines the
  drawn ground can differ from `HeightAt` by what a straight line over four
  cells hides.
- **Nothing off the screen.** A piece wholly outside the view is not drawn,
  and for a shadow map one outside the light's view; a shadow's detail follows
  the camera's.
- **Light that does not change with the level.** With the terrain shader the
  sun lights the ground from the shape map's normal, made from the finest
  heights, not from the corners drawn. A coarse piece is lit as the finest
  is. Its paint is blended between the corners it draws, so paint finer than
  its cells fades from afar.

In the editor's 1695 x 830 Play view of the test scene (257 corners to a
side, 147,456 triangles at the finest), 27 of 64 pieces were off the screen,
and the ground drew 78,016 triangles at Pixel Error 3 and 32,268 at 16, with
0.26% of the screen's pixels different from the finest.

## Cost

Baked in the editor, never in a game; the generator, the mesh and the ground
map took this long on one core when the ground was made as a scene loaded:

| Resolution | Corners | Time on a desktop PC |
|---|---|---|
| 129 | 16,641 | 117 ms |
| 257 | 66,049 | 501 ms |
| 513 | 263,169 | 2.2 s |

The heights, the mesh and its levels are kept in external memory (PSRAM on a
board). At 257 the mesh is 2.9 MB of corners (44 bytes each, its paint in)
and 2.4 MB of indices, each corner's paint again 0.8 MB, and the shape map
4 MB.

## Tests

`tests/TerrainGeneratorTests.cpp`: the same numbers make the same ground, the
heights span the height asked for, erosion wears it, resolutions round to
one more than a power of two, the mesh is well formed, its ground faces up,
pieces meet corner for corner at every level, a packed piece owns its
corners, each level is coarser and strays further than the one
before, near pieces are drawn finer than far ones and pieces behind the
camera not at all, no crack opens round a hole at any level, and `Sample`
agrees with the corners.
`tests/TerrainTexturesTests.cpp`: a photo's colour is its average, from any
texel format, and a missing one is grey; a layer texture's alpha is its
photo's height, or its brightness when the photo has none; each corner carries its layers, up
to the eighth, adding up to 255, and the colour they mix to; no weights is
the first layer; the shape map faces as the ground does; the rules lay the
ground, rock and snow, more bare earth lays more earth, and a rule's layer
past the count falls to the ground layer; the `.terrain` file reads back as
it was written, and one with more than eight layers is not read; a baked
terrain loads as it was baked; eight layers are told apart; and a hole is
cut from the ground, keeping its shape at the coarsest level.

## Water

Add an object with a **Mesh** and a **Water** at the height of the water: a
level sheet, Size across, centred on the object. Where the ground dips below
it the ground makes its shore, so a terrain with a basin has a lake, and one
whose rules lay sand below a Shore Line has a beach round it.

| Setting | What it does |
|---|---|
| Size | How wide the sheet is, in metres. |
| Color | The water's own colour in the deep, seen looking down into it. |
| Clear Depth | How deep the eye sees into it, in metres: the ground shows through water shallower than this. Small for murky water, large for a clear lake. |
| Ripples | How rough the surface is: 0 a still mirror, 1 a breeze's ripples. |
| Ripple Size | How long a ripple is, in metres. |
| Reflection | What it reflects. Mirror: the hills, trees and clouds round it, right from any angle; the scene is drawn once more for it, small. Screen: read from the frame already drawn; only what is on the screen. Probe: the scene round the water, drawn small now and then from above its middle, for one read a pixel; what stands near the water does not line up with it exactly. Off: nothing drawn for it, for nothing: a sky painted from the light's colours, a darker band under the far shore, and more of its own deep colour. |
| Shadows | The shade of clouds and the shadows of hills and trees darken its own colour and foam, and no sun glints in them; what it mirrors keeps its own light. Off costs a third less on a small GPU. |
| Style | Natural: the bed fades into the deep and it mirrors clearly. Stylized: a soft fade of colour from the shore to the deep, a softer mirror, white ripple streaks, sharp sparkles and a white line of foam along the shore. Both cost the same. |

Over the scene's Terrain it knows how deep it is and what colour its bed
is, from an image it makes of the ground under it (a texel a cell of the
ground, made again when either moves or the terrain changes). In the shallows it is clear and pale, and the
ground shows through; in the deep it is its own colour; and where it laps
the shore a faint line of foam comes and goes. It draws the bed under it
itself and is solid; only a film at its very edge is laid over the ground,
and fades into it. With no Terrain in the scene it is deep everywhere.

It mirrors the scene, more at a grazing angle: the hills, trees and clouds
round it, and glints towards the strongest directional light. With
Reflection on Mirror, where the display draws through OpenGL the scene is
drawn once more for it, small
(half the frame's size) and turned over in the water's plane (deki-3d's
`MirrorAt`), so what it mirrors is right from any angle: looking down at
the water at your feet, the hills' tops are in it though they are off the
screen. The ground draws into that image with its colour and light alone,
and nothing laid over the scene (rain, the water's own edge) is in it. On a
small GPU that second drawing can cost as much as the scene itself.

With Reflection on Screen it reads what it reflects from the frame already
drawn and its depth (deki-3d's `uLastFrame` and `uLastFrameDepth`), as most
games do: nothing is drawn twice. It follows the mirrored line of sight in
steps until it passes behind what was drawn, so the hills, the shore and
the trees sit where they should, and a tree between the eye and the water
is not reflected. What it meets nothing for is taken to be far off; what
is off the top of the screen, the sky's colour takes its place. With Reflection Off it
shows a sky painted from the light's colours, pale at the horizon and
deeper overhead, with the land round it a darker band under the far shore;
on a board that draws in software it mirrors the sky's colour at the
horizon.

Along the shore the ground is wet: the terrain's shader darkens a band of
it at the water line, and the water's edge laps up the beach and draws
back.

## Detail

The Terrain's **Detail** says how much fine detail the ground is drawn
with, where its shader is terrain.shader (its `uVariant`). **Low**: the
layers' colours and the shape map's light alone, the cheapest. **Medium**
(the default): each layer's photo close by, one read a pixel, two near an
edge between layers. **High**: each layer's relief as well, so its bumps
catch the sun as bump mapping has them, for one more read a layer: the
layer's height (its photo's alpha) here against a step towards the sun. A
program has nothing of the steps above its own.

A project can leave a part out for every terrain, in Project Settings >
Terrain: **Photos** off draws every terrain as Low, **Relief** off draws a
High terrain as Medium. **Relief Distance** keeps the relief but draws it
only that near the camera, in metres (in steps of 3, up to 39): its bumps
fade out towards there, and the ground past it is drawn as Medium. At 0
it is drawn wherever a photo is fine enough to show any. They are for a
device that cannot afford the part: it has its own value in its platform
(`platforms/<id>/settings/packages/deki-terrain/terrain.json`, as
`{ "Terrain": { "reliefDistance": 12 } }`), and the scenes stay as they
were made.

## Patches and Crags

A terrain's **Patches** (0 to 2) makes the ground's colour patchy: lighter
and darker tens of metres across, drier and lusher in wider patches, as no
meadow is one green; it is in the corners' colours. **Crags** (0 to 2) gives
steep ground the ledges and lumps of rock in the light on it, which a mesh
of the ground is too coarse to have; it is in the shape map. Both are 1 by
default and 0 for none, and cost nothing to draw.
