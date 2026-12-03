# deki-placement

> **Experimental.** New and unreleased. The component's properties and the
> file formats may change without a migration path.

Models placed over the ground with a brush, for the Deki engine: rocks,
trees, fences, whatever a project has a model of.

Part of [Deki Engine](https://github.com/dekiengine/deki-engine). Needs
[deki-terrain](https://github.com/dekiengine/deki-terrain), whose ground the
objects stand on and whose Brushes row the brush is in, and
[deki-3d](https://github.com/dekiengine/deki-3d), which draws them.

## Using it

Select the **Terrain** and pick **Place** in its Brushes row, in the Scene
view's 3D view.

1. **New Placement** makes a `.placement` file in `assets/placements` and, under
   the Terrain, an object named Objects with a **Mesh** and a **Placement**
   that draws the file.
2. **Add Model** adds a kind of object: any model of the project. Add as
   many as you like; the one marked `>` is the one the brush lays.
3. Drag over the ground. The brush lays objects of the marked kind inside
   its ring, by chance, none nearer another than the kind's Spacing. With
   **Shift** it takes out every object under it. A stroke is one step of
   Undo.

Brush Size and Strength are the Terrain's own sliders: the ring's radius, and
how fast objects appear. Each kind has:

| Setting | What it does |
|---|---|
| Spacing | The least metres between two objects. Two kinds keep half of each one's. |
| Smallest, Largest | A new object's size is between these, times its model's own. |
| Random Turn | A new object is turned by chance round its own up. |
| Lean | How far the kind's objects tip with the slope they are on: 0 stands straight, as a tree does, 1 lies on the slope, as a rock does. |
| Sink | How far they are set into the ground, as a share of their height. |

Lean and Sink are the kind's: changing them moves the objects already laid.
The rest are what the brush gives a new object.

The **Placement** itself has two settings:

| Setting | What it does |
|---|---|
| Distance | The farthest any object is drawn, in metres. |
| Smallest | Objects are drawn while at least this many pixels tall, so small ones go first with distance and a small screen draws fewer than a large one. |

Keep the Objects object a child of the Terrain's and unmoved: an object's
place is kept as x and z on the ground, and the Placement stands it on the
ground when the scene loads (the Terrain's `HeightAt` and `NormalAt`). Shape
the ground again and the objects follow it. Without a Terrain the objects
stand at height 0.

## How they are drawn

The objects are merged once, when the scene loads, into one mesh in batches:
the objects of one kind in one square of ground, a batch for each of the
model's materials. A batch is one draw whatever it holds, so a thousand rocks
cost a GPU a few dozen draws, not a thousand.

The squares are the Terrain's, each cut into whole pieces about 40 metres a
side. For every view (the camera, a light's shadows, water's mirror image):

- a square out of sight, past Distance, or whose tallest object is under
  Smallest pixels is not drawn;
- one that is drawn is drawn at the cheapest level whose outline strays
  from the whole model by no more than **Pixel Error** pixels on the screen
  (1 by default), from the square's nearest point: so a change of level
  does not show, and a level that changes a model's shape a lot waits
  until the model is small;
- the nearest squares are drawn first, so a GPU skips the pixels of far
  objects hidden behind near ones.

The objects are plain meshes with their models' materials: they take the
scene's light, shadows, weather and haze and show in water's mirror image.
The Mesh's own settings (shading, tint, shadows, shader) apply to all of them.

## Levels of detail

When a `.placement` is baked, each model gets two cheaper levels by collapsing
its edges (deki-3d's `SimplifyMesh`): half its triangles, then a fifth. A
level is a list of the model's own corners, so it costs its indices alone.
The bake also measures how far each level strays from the whole model: the
farthest any corner of the model lies from the level's surface, which is
what Pixel Error weighs.

Collapsing stops at hard edges and at seams in the texture coordinates, as
moving one would open a crack. A model that is all hard edges, as many
low-poly ones are, gets little cheaper or not at all: then it has one cheaper
level or none, and is drawn as it is. `placement_info` tells each kind's
triangles at every level and how far each level strays (`levelErrors`).

A kind's Far Impostor, pictures of its model from all round it (deki-impostors),
is drawn in an object's place once it is under Far From pixels tall: one card
an object, lit as the model is. Without one, a kind's Far Model is drawn
there, and without that its cheapest level.

## Cost

Each object costs its model's corners again in memory, 36 bytes a corner,
and three indices of 4 bytes a triangle for each level: a thousand rocks of
200 corners and 300 triangles are about 7 MB for the corners and 6 MB for
the indices. The `.placement` file itself is small: 20 bytes an object.

On the screen the cost is the triangles drawn. One measure, in the editor's
Scene view of a 2 km valley: 99 trees of 1,364 triangles, all beyond 100
metres, drew 686 triangles each, 68,000 in all, over a ground of 65,000.
Nothing is measured on a device yet.

## Tools

For the command line and agents (`--tool`, the MCP server):

| Tool | What it does |
|---|---|
| `placement_create` | Makes an empty `.placement` file. |
| `placement_paint` | Lays objects of a model in a disc as the brush does, or takes a disc's objects out. Sets the kind's settings. |
| `placement_info` | A file's kinds, how many objects each has, and each model's triangles and error at every level. |

## Files

| File | What it is |
|---|---|
| `.placement` | What is authored: the kinds and where each object is. |
| baked | What a game loads: the same, with each kind's cheaper levels. The editor bakes it into its cache and into each build, and again when a model is imported again. A build ships the models with it. |

## Tests

`tests/PlacementTests.cpp`: the file's round trip, the brush's spacing and
edges, taking objects and kinds out, and the cheaper levels of a model that
has them and of one that has none.
