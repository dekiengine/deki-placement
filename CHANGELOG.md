# Changelog

Notable changes to `deki-scatter`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Added
- **Scatter.** A component that draws models scattered over the ground
  from a `.scatter` file: the objects merged into batches a square of
  ground and a material each, left out when out of sight, past its
  Distance or under its Smallest pixels, and drawn with fewer triangles
  when small on the screen. Each object is stood on the Terrain when the
  scene loads, so the ground can be shaped again under them.
- **The Objects brush**, in the Terrain's Brushes row: New Objects makes
  the file and the object that draws it, Add Model adds a kind, and a
  drag lays objects of the marked kind, none nearer another than its
  Spacing; Shift takes them out. Each kind has its sizes, Random Turn,
  Lean and Sink. A stroke is one step of Undo.
- **Cheaper levels.** A baked scatter has each model at half and at a
  fifth of its triangles, as lists of the model's own corners; a model
  that gets no cheaper is drawn as it is.
- **`scatter_create`, `scatter_place` and `scatter_info` tools**, for the
  command line and agents.
