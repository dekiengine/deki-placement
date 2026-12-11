# Changelog

Notable changes to `deki-placement`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Changed
- Code moved off C idioms, with no change in behaviour: `[[maybe_unused]]` in
  place of `(void)x`, `()` in place of `(void)` in parameter lists,
  `std::unique_ptr` in place of `delete` on each error path.

## 0.50.0

### Changed
- **Far shadows from the far look**: into the sun's far map (deki-3d) each
  square casts with its far impostor, or its far model where it has none,
  so a forest far off shades the ground without drawing its whole trees.
  Its objects stand on the ground (`Mesh3D::standsOnGround`): drawn nearer
  the sun by the far map's wider bias, so a far tree is not lifted out of
  its own shadow.
- **Far From**, a setting: how few pixels tall an object is on the screen
  when it takes its far model (70, as before; 0 for never). It was fixed.
- **Levels of detail by how far they stray, not by size**: a square of
  objects is drawn at the cheapest level whose outline strays from the
  whole model by no more than **Pixel Error** pixels (a new setting, 1 by
  default), from its nearest point. It was drawn at half the triangles
  once its tallest object was under 200 pixels tall, so on a 480-pixel
  screen a tree changed shape about 20 metres away, as large as half the
  screen. The bake measures each level's error (the farthest corner of the
  model from the level's surface; `placement_info`'s `levelErrors`), so
  baked placements are made again (format 4). A far model still takes
  over below 70 pixels.
- **Renamed from deki-scatter to deki-placement**: the package, its
  component (Placement, was Scatter), its files (`.placement` in
  `assets/placements`, were `.scatter` in `assets/scatters`), the brush in
  the Terrain's Brushes row (Place, was Objects) and its tools
  (`placement_create`, `placement_paint`, `placement_info`, were
  `scatter_create`, `scatter_place`, `scatter_info`). A scene saved with
  the old component and its `scatter` property loads as before and is
  saved under the new names. A `.scatter` file is renamed to `.placement`
  by hand (or with the editor's move), keeping its `.data` beside it.

### Fixed
- **No longer runs the RG40XX H out of memory looking over a forest**: the
  far models' and impostors' corners go after every whole and mid model's,
  square by square. Laid among the whole models', a draw of far squares
  spanned most of the corners, and a Mali GPU keeps room for every corner
  in a draw's span: up to 470 MB of the handheld's 1 GB, and the game was
  stopped looking north in the Sky scene. It now holds 199 MB all round.
- **Far and mid models in a build**: a build shipped each kind's model
  but not its far and mid models, so a game drew every object whole at any
  distance (far trees swayed). On the RG40XX H the trees of a meadow view
  went from 26 to 10.5 ms, 187k to 52k triangles.
- **Trees sway smoothly as the wind turns**: the gusts roll across the
  ground with the air (deki-3d's `uWind`) from waves fixed to it. Laid
  along the wind, they turned with it about the world's middle, and far
  from it a whole forest jumped.

### Added
- **Ground Blend**: the foot of a model is drawn as the ground it stands
  in, so it grows out of the grass or the sand instead of ending in a
  line. The ground's own layers lie on the foot as they do on the ground
  round it, folded up the model from where it meets the ground and lit
  as the model is, and fade out a little way up. Where the two meet is
  shaded, darkest in the crease and fading out wide and soft (ambient
  occlusion): a ring of plain dark triangles on the ground round the
  foot, and the model's own base again a little way up, no texture and
  no light. **Blend** on
  a kind (a share of its height; placement_paint's `blend`) does it for
  objects laid with the brush, and the new **Ground Blend** component for
  a model or a primitive beside its Mesh, with a Height in metres. The
  feet are cut out once when the scene loads, as a small mesh of their
  own laid over the models (deki-3d's `ProvideLaidOver`) and drawn with
  the Terrain's own material (`GroundCoat`): the models are drawn as
  ever, and a GPU draws a foot's pixels a second time as the ground's.
  Feet under two pixels high, or under Smallest, are left out. A kind
  with Blend does not sway in the Wind. Placements and their bakes are
  format 5 and 6; older ones load with no blend.
- **Far Impostor, a kind's**: pictures of its model from all round it and
  above (a deki-impostors `.impostor`), drawn in an object's place once it
  is under Far From pixels tall, in place of the far model: one card an
  object, facing the eye, lit pixel by pixel as the model is, with the
  sun's shadow on it. **Bake Far Impostor** in the Place brush pictures the
  kind's model into `assets/impostors/<model>.impostor`; **Pick** takes one
  made before, and placement_paint's `farImpostor` sets it. A build ships
  it with the kind's models. Drawn on a GPU; a build without one draws the
  far model. The `.placement` file is version 4 and the baked file version
  5; older ones still load. On the RG40XX H a meadow of trees with
  impostors far off draws 16k triangles and takes 27.2 ms a frame, against
  30.9 ms drawn whole; far off, the cards are within about 1% of the whole
  trees' colour.
- **Reflected**, on a Placement: off keeps its objects out of the water's
  reflection. On the RG40XX H the lake valley's trees cost 15 to 24 ms a
  frame drawn again in the lake's mirror image.
- **Far Model, a kind's**: a model drawn in an object's place once it is a
  few dozen pixels tall (and into shadow maps), such as an impostor of a
  few solid panels cut to its outline, so a far forest costs little. Set in
  the Place brush (Pick Far Model) or placement_paint's `farModel`. The
  .placement and baked files are version 2; version 1 still loads.
- **Wind, on the Placement**: the objects sway, their tops bending the way
  the wind blows (Wind Direction) in gusts that roll across the ground,
  their feet still; sway.shader moves the corners on the GPU by how far up
  their model they are, which the Placement keeps in each corner's alpha.
- **Placement.** A component that draws models placed over the ground
  from a `.placement` file: the objects merged into batches a square of
  ground and a material each, left out when out of sight, past its
  Distance or under its Smallest pixels, and drawn with fewer triangles
  when small on the screen. Each object is stood on the Terrain when the
  scene loads, so the ground can be shaped again under them.
- **The Place brush**, in the Terrain's Brushes row: New Placement makes
  the file and the object that draws it, Add Model adds a kind, and a
  drag lays objects of the marked kind, none nearer another than its
  Spacing; Shift takes them out. Each kind has its sizes, Random Turn,
  Lean and Sink. A stroke is one step of Undo.
- **Cheaper levels.** A baked placement has each model at half and at a
  fifth of its triangles, as lists of the model's own corners; a model
  that gets no cheaper is drawn as it is.
- **`placement_create`, `placement_paint` and `placement_info` tools**, for the
  command line and agents.
