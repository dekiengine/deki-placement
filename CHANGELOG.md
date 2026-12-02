# Changelog

Notable changes to `deki-placement`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Changed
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
- **Far and mid models in a build**: a build shipped each kind's model
  but not its far and mid models, so a game drew every object whole at any
  distance (far trees swayed). On the RG40XX H the trees of a meadow view
  went from 26 to 10.5 ms, 187k to 52k triangles.
- **Trees sway smoothly as the wind turns**: the gusts roll across the
  ground with the air (deki-3d's `uWind`) from waves fixed to it. Laid
  along the wind, they turned with it about the world's middle, and far
  from it a whole forest jumped.

### Added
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
