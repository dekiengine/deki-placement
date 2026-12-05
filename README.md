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
| Blend | How far up them the ground reaches, as a share of their height: their feet are drawn as the ground they stand in, fading out upwards. 0 for none. |

Lean, Sink and Blend are the kind's: changing them changes the objects
already laid. The rest are what the brush gives a new object.

A kind with Blend does not sway in the Wind: the ground on its foot would
not sway with it. It is for rocks, stumps and walls; leave it at 0 for trees
and plants.

## Ground Blend

A model standing on the ground ends in a line where it meets it. **Blend**
on a kind, and the **Ground Blend** component for a model that is not laid
with the brush, take the line away: the foot is drawn as the ground it
stands in. The ground's own layers lie on it as they do on the ground round
it, folded up the model, and fade out a little way up, so a rock sits in the
grass or the sand it lies on. And where the two meet it is a little
darker, as a crease that little light gets into is (ambient occlusion): a
wide, soft shade on the ground round the foot and up the model's base,
darkest in the crease, that keeps it from seeming to float.

Put **Ground Blend** on the object beside its **Mesh** (a cabin, a well, a
standing stone; a model or a primitive). It has one setting:

| Setting | What it does |
|---|---|
| Height | How high up the model the ground reaches, in metres above the ground under each part. The edge is drawn about half way up, broken up by the ground's own texture. |

A little goes a long way: 0.2 m on a cabin, a tenth of a rock's height.

Both cut the feet out once, when the scene loads, and again when the model,
its place or the ground changes: the model's triangles near the ground,
cut where the ground's reach ends and along the ground, each corner told
what the ground is under it (the Terrain's `CoatCorner`). They are a small
mesh of their own, laid over the models (deki-3d's `ProvideLaidOver`) and
drawn with the Terrain's own material (`GroundCoat`), so the foot has the
ground's layers and shader whatever the Terrain's are, laid along the
model's surface from where it meets the ground and lit as the model is:
its corners keep the model's normals. The models
are drawn as ever, and nothing is worked out a frame.

A GPU draws a foot's pixels a second time, as the ground's, which costs
what the ground costs there. So the feet are left out where they would not
show: a foot under two pixels high, a kind's feet smaller than Smallest,
and in shadow maps and the mirror. Without a GPU there are no feet. A
model's parts with holes, or laid over what is behind them, get none.

The shade is in two parts, drawn dark and see-through with no texture and
no light (`FootShade`). On the ground, a ring of triangles round each
foot, out from every edge where the model meets the ground, six times as
far as the ground reaches up it, falling off fast and then slowly
(`ShadeLeft`), so there is no edge to see where it ends. On the model, its
own triangles again from the ground up, twice as high as the ground
reaches, lighter than the ring and fading between their corners. A corner
of shade costs a small GPU as much as a corner of the model, so the shade
is kept to few of them, and a Placement draws it only for the squares
round the camera, nearer than it draws the feet.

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
edges, taking objects and kinds out, the cheaper levels of a model that
has them and of one that has none, a kind's Blend through the file and the
bake, and how a triangle is cut to its foot.
