// Placements in the editor: the .placement asset type and its bake, the Objects
// brush in the Terrain's Brushes row, and the `placement_*` tools.
//
// The brush is the Terrain's guest (deki-terrain's TerrainBrush.h): the
// Terrain finds the ground under the mouse and tells the brush where each
// dab lands. A dab lays objects of the chosen kind by chance in the brush's
// ring, none nearer another than the kind's Spacing; with Shift it takes
// objects out. While a stroke lasts the Placement draws the objects as they
// are laid; when it ends the file is saved and baked, the whole stroke one
// step of Undo.
//
// A .placement file is what is authored (PlacementSource.h). The editor bakes it
// into what a game loads (PlacementAsset.h): into the asset cache for its own
// views, and per target when a build is exported. Its models are part of
// what it is baked from, so importing one again bakes it again.
#ifdef DEKI_EDITOR

#include "PlacementSource.h"

#include "../PlacementAsset.h"
#include "../PlacementComponent.h"

#include "deki-3d/MeshAsset.h"
#include "deki-impostors/ImpostorAsset.h"
#include "deki-impostors/editor/ImpostorModelBake.h"
#include "deki-terrain/TerrainComponent.h"
#include "deki-terrain/editor/TerrainBrush.h"

#include <deki-editor/AssetDatabase.h>
#include <deki-editor/AssetPicker.h>
#include <deki-editor/AssetPipeline.h>
#include <deki-editor/AssetTypeRegistry.h>
#include <deki-editor/CliTool.h>
#include <deki-editor/Command.h>
#include <deki-editor/CommandHistory.h>
#include <deki-editor/EditorApplication.h>
#include <deki-editor/EditorComponents.h>
#include <deki-editor/EditorExtension.h>
#include <deki-editor/EditorRegistry.h>
#include <deki-editor/EditorUI.h>
#include <deki-editor/Localization.h>
#include <deki-editor/Paths.h>
#include <deki/LogSystem.h>
#include <deki/Object.h>
#include <deki/assets/AssetManager.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace DekiEditor
{

namespace
{

using json = nlohmann::json;
namespace fs = std::filesystem;
using namespace DekiPlacement;

class PlacementAssetType : public AssetTypeEditor
{
public:
    const char* GetTypeName() const override { return PlacementAsset::kAssetTypeName; }
    const char* GetDisplayName() const override { return TrMark("Placement"); }
    std::vector<std::string> GetExtensions() const override { return { ".placement" }; }
};

REGISTER_EDITOR(PlacementAssetType)

bool PlacementReadBytes(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool PlacementWriteBytes(const std::string& path, const uint8_t* data, size_t size)
{
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(out);
}

bool LoadPlacement(const std::string& absolutePath, PlacementSource& out, std::string& error)
{
    std::vector<uint8_t> bytes;
    if (!PlacementReadBytes(absolutePath, bytes))
    {
        error = "cannot read " + absolutePath;
        return false;
    }
    return DecodePlacementSource(bytes.data(), bytes.size(), out, error);
}

/// A model as the editor compiled it, from the asset cache, for its cheaper
/// levels: the same corners in the same order a game loads.
bool ReadModel(const std::string& projectPath, const std::string& guid, ModelGeometry& out)
{
    std::vector<uint8_t> bytes;
    Deki3D::MeshAsset model;
    if (guid.empty() || !PlacementReadBytes(GetCachePath(projectPath, guid), bytes) ||
        !model.LoadFromMemory(bytes.data(), bytes.size()))
    {
        return false;
    }
    const Deki3D::Mesh3D& mesh = model.View();
    out.positions.resize(static_cast<size_t>(mesh.vertexCount) * 3);
    for (uint32_t v = 0; v < mesh.vertexCount; ++v)
    {
        std::memcpy(&out.positions[static_cast<size_t>(v) * 3],
                    static_cast<const uint8_t*>(mesh.VertexAt(v)) + mesh.layout.positionOffset, sizeof(float) * 3);
    }
    out.indices.resize(mesh.indexCount);
    for (uint32_t i = 0; i < mesh.indexCount; ++i)
    {
        out.indices[i] = mesh.IndexAt(i);
    }
    out.submeshes.clear();
    for (uint16_t s = 0; s < mesh.submeshCount; ++s)
    {
        out.submeshes.push_back(PlacementRange{ mesh.submeshes[s].firstIndex, mesh.submeshes[s].indexCount });
    }
    return true;
}

/// Bakes the .placement at `sourcePath` into what a game loads, at `outPath`.
bool BakePlacementFile(const std::string& sourcePath, const std::string& projectPath, const std::string& outPath,
                     std::string& error)
{
    PlacementSource source;
    if (!LoadPlacement(sourcePath, source, error))
    {
        return false;
    }
    const ModelReader models = [&](const std::string& guid, ModelGeometry& out)
    { return ReadModel(projectPath, guid, out); };
    PlacementAsset baked;
    Deki::Buffer<uint8_t> bytes;
    if (!BakePlacement(source, &models, baked) || !baked.Encode(bytes) ||
        !PlacementWriteBytes(outPath, bytes.Data(), bytes.Count()))
    {
        error = "the placement could not be baked";
        return false;
    }
    return true;
}

/// Saves `source` at `relative` in the project and has the editor bake it
/// and show it again.
bool SavePlacement(const std::string& projectPath, const std::string& relative, const PlacementSource& source)
{
    std::vector<uint8_t> bytes;
    if (!EncodePlacementSource(source, bytes) ||
        !PlacementWriteBytes((fs::path(projectPath) / relative).string(), bytes.data(), bytes.size()))
    {
        DEKI_LOG_ERROR("deki-placement: %s could not be saved", relative.c_str());
        return false;
    }
    AssetDatabase::ImportAsset(relative);
    EditorApplication::Get().RequestAssetInvalidation();
    if (Deki::AssetManager* assets = Deki::AssetManager::Get())
    {
        assets->AdvanceEpoch();
    }
    return true;
}

/// One change to a .placement file, as its bytes before and after: undone by
/// writing the old ones back.
class PlacementFileCommand : public Command
{
public:
    PlacementFileCommand(std::string description, std::string projectPath, std::string relative,
                       std::vector<uint8_t> before, std::vector<uint8_t> after)
        : m_Description(std::move(description)),
          m_ProjectPath(std::move(projectPath)),
          m_Relative(std::move(relative)),
          m_Before(std::move(before)),
          m_After(std::move(after))
    {
    }

    std::string GetDescription() const override { return m_Description; }
    void Execute() override { Write(m_After); }
    void Undo() override { Write(m_Before); }

private:
    void Write(const std::vector<uint8_t>& bytes) const
    {
        PlacementSource source;
        std::string error;
        if (DecodePlacementSource(bytes.data(), bytes.size(), source, error))
        {
            SavePlacement(m_ProjectPath, m_Relative, source);
        }
    }

    std::string m_Description;
    std::string m_ProjectPath;
    std::string m_Relative;
    std::vector<uint8_t> m_Before;
    std::vector<uint8_t> m_After;
};

/// Records `after` as an undoable change of the file at `relative`, whose
/// bytes were `before`, and saves it.
void ChangePlacement(const char* description, const std::string& projectPath, const std::string& relative,
                   const std::vector<uint8_t>& before, const PlacementSource& after)
{
    std::vector<uint8_t> bytes;
    if (!EncodePlacementSource(after, bytes))
    {
        return;
    }
    CommandHistory::Instance().Execute(
        std::make_unique<PlacementFileCommand>(description, projectPath, relative, before, std::move(bytes)));
}

/// A free name for a new placement under assets/placements.
std::string NewPlacementPath(const std::string& projectPath, const std::string& name)
{
    std::string base;
    for (char c : name)
    {
        base += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_';
    }
    if (base.empty())
    {
        base = "objects";
    }
    for (int n = 0;; ++n)
    {
        const std::string relative = "assets/placements/" + base + (n == 0 ? "" : "-" + std::to_string(n)) + ".placement";
        if (!fs::exists(fs::path(projectPath) / relative))
        {
            return relative;
        }
    }
}

/// The GUID of what the picker or a tool named: a GUID as it is, a project
/// path through the database.
std::string GuidOf(const std::string& picked)
{
    if (picked.find('/') == std::string::npos && picked.find('\\') == std::string::npos &&
        picked.find('.') == std::string::npos)
    {
        return picked;
    }
    return AssetDatabase::AssetPathToGUID(picked);
}

/// The first Placement among the children of `object`, or null.
PlacementComponent* PlacementUnder(Deki::Object* object)
{
    if (!object)
    {
        return nullptr;
    }
    for (Deki::Object* child : object->GetChildren())
    {
        if (PlacementComponent* found = child->GetComponent<PlacementComponent>())
        {
            return found;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// The brush
// ---------------------------------------------------------------------------

class ObjectsBrush : public TerrainBrush
{
public:
    const char* Name() const override { return Tr("Place"); }

    void DrawSettings(const TerrainGround& ground) override
    {
        auto& ui = EditorUI::Get();
        PlacementComponent* placement = PlacementUnder(ground.object);
        if (!placement || !placement->placement.HasGuid())
        {
            if (ui.ActionButton(TrLabel("New Placement")))
            {
                Create(ground, placement);
            }
            ui.Hint(Tr("Makes a .placement file in assets/placements and, under the Terrain, the object that draws "
                       "it."));
            ShowError();
            return;
        }
        const std::string relative = AssetDatabase::GUIDToAssetPath(placement->placement.guid);
        if (relative.empty() || !Load(ground.projectPath, relative))
        {
            ShowError();
            return;
        }

        // The kinds: the one the brush lays marked.
        int remove = -1;
        for (int k = 0; k < static_cast<int>(m_Source.kinds.size()); ++k)
        {
            const std::string path = AssetDatabase::GUIDToAssetPath(m_Source.kinds[static_cast<size_t>(k)].model);
            const std::string name = path.empty() ? std::string(Tr("(missing model)")) : fs::path(path).stem().string();
            const std::string label =
                (k == Kind() ? std::string("> ") : std::string()) + name + "##kind" + std::to_string(k);
            if (ui.Button(label.c_str()))
            {
                m_Kind = k;
            }
            ui.SameLine();
            const std::string removeLabel = std::string(Tr("Remove")) + "##removeKind" + std::to_string(k);
            if (ui.Button(removeLabel.c_str()))
            {
                remove = k;
            }
        }
        if (remove >= 0)
        {
            PlacementSource after = m_Source;
            after.RemoveKind(remove);
            ChangePlacement(Tr("Remove a kind of object"), ground.projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
            return;
        }
        if (m_Source.kinds.size() < static_cast<size_t>(kMaxKinds) && ui.ActionButton(TrLabel("Add Model")))
        {
            std::string picked;
            m_Picker.Open("placementModel", {}, AssetFilterType::All, picked, Deki3D::MeshAsset::kAssetTypeName);
        }
        std::string picked;
        if (m_Picker.Draw("placementModel", picked) && !picked.empty())
        {
            AddModel(ground.projectPath, relative, picked);
            return;
        }
        if (m_Source.kinds.empty())
        {
            ui.Hint(Tr("Add a model of the project: a rock, a tree, anything. Then drag over the ground to lay it."));
            ShowError();
            return;
        }

        // The chosen kind's settings, saved when the mouse lets go.
        PlacementSourceKind& kind = m_Source.kinds[static_cast<size_t>(Kind())];
        bool changed = false;
        changed |= ui.SliderField(Tr("Spacing"), &kind.spacing, 0.2f, 50.0f);
        changed |= ui.SliderField(Tr("Smallest"), &kind.sizeMin, 0.05f, 10.0f);
        changed |= ui.SliderField(Tr("Largest"), &kind.sizeMax, 0.05f, 10.0f);
        changed |= ui.Checkbox(Tr("Random Turn"), &kind.randomTurn);
        changed |= ui.SliderField(Tr("Lean"), &kind.lean, 0.0f, 1.0f);
        changed |= ui.SliderField(Tr("Sink"), &kind.sink, 0.0f, 0.5f);
        changed |= ui.SliderField(Tr("Blend"), &kind.blend, 0.0f, 1.0f);
        {
            const std::string farPath = AssetDatabase::GUIDToAssetPath(kind.farModel);
            const std::string farName =
                kind.farModel.empty() ? std::string(Tr("(none)")) : fs::path(farPath).stem().string();
            ui.ValueText((std::string(Tr("Far Model")) + ": " + farName).c_str());
            if (ui.Button(TrLabel("Pick Far Model")))
            {
                std::string none;
                m_Picker.Open("placementFarModel", {}, AssetFilterType::All, none, Deki3D::MeshAsset::kAssetTypeName);
            }
            if (!kind.farModel.empty())
            {
                ui.SameLine();
                if (ui.Button(TrLabel("Clear Far Model")))
                {
                    kind.farModel.clear();
                    m_Unsaved = true;
                }
            }
            std::string farPicked;
            if (m_Picker.Draw("placementFarModel", farPicked) && !farPicked.empty())
            {
                kind.farModel = GuidOf(farPicked);
                m_Unsaved = true;
            }
        }
        {
            const std::string cardsPath = AssetDatabase::GUIDToAssetPath(kind.farImpostor);
            const std::string cardsName =
                kind.farImpostor.empty() ? std::string(Tr("(none)")) : fs::path(cardsPath).stem().string();
            ui.ValueText((std::string(Tr("Far Impostor")) + ": " + cardsName).c_str());
            if (ui.Button(TrLabel("Bake Far Impostor")))
            {
                // Pictures of the kind's model, from all round it, into
                // assets/impostors/<model>.impostor: baked over as it changes.
                DekiImpostors::ModelBake bake;
                m_Error.clear();
                if (DekiImpostors::BakeModelImpostor(ground.projectPath, kind.model, bake, m_Error))
                {
                    kind.farImpostor = bake.guid;
                    m_Unsaved = true;
                }
            }
            ui.SameLine();
            if (ui.Button(TrLabel("Pick")))
            {
                std::string none;
                m_Picker.Open("placementFarImpostor", {}, AssetFilterType::All, none,
                              DekiImpostors::ImpostorAsset::kAssetTypeName);
            }
            if (!kind.farImpostor.empty())
            {
                ui.SameLine();
                if (ui.Button(TrLabel("Clear")))
                {
                    kind.farImpostor.clear();
                    m_Unsaved = true;
                }
            }
            std::string cardsPicked;
            if (m_Picker.Draw("placementFarImpostor", cardsPicked) && !cardsPicked.empty())
            {
                kind.farImpostor = GuidOf(cardsPicked);
                m_Unsaved = true;
            }
        }
        kind.sizeMax = std::max(kind.sizeMax, kind.sizeMin);
        m_Unsaved |= changed;
        if (m_Unsaved && !ui.IsMouseDown(0) && !m_Stroking)
        {
            m_Unsaved = false;
            ChangePlacement(Tr("Change a kind of object"), ground.projectPath, relative, m_Bytes, m_Source);
            m_Loaded.clear();
        }
        ui.ValueText((std::to_string(m_Source.placements.size()) + " " + Tr("objects")).c_str());
        ui.Hint(Tr("Drag over the ground to lay objects of the marked kind, none nearer another than Spacing; "
                   "Strength is how fast. With Shift, takes out every object under the brush. Lean tips an object "
                   "with the slope it is on, as a rock lies; Sink sets it into the ground. A Far Impostor or Far "
                   "Model is drawn in an object's place once it is a few dozen pixels tall, so a far forest costs "
                   "little: the impostor is pictures of the model from all round it, one card an object, lit as "
                   "the model is; a far model is a few flat panels cut to its outline."));
        ShowError();
    }

    void BeginStroke(const TerrainGround& ground) override
    {
        m_Placement = PlacementUnder(ground.object);
        m_Stroking = false;
        if (!m_Placement || m_Loaded.empty())
        {
            return;
        }
        m_Stroking = true;
        m_Stroked = false;
        m_StrokeBefore = m_Bytes;
        m_Owed = 0.0f;
    }

    void Dab(const TerrainGround& ground, const TerrainDab& dab) override
    {
        if (!m_Stroking || PlacementUnder(ground.object) != m_Placement)
        {
            return;
        }
        int changed = 0;
        if (dab.shift)
        {
            changed = RemoveInDisc(m_Source, dab.place.x, dab.place.z, dab.size);
        }
        else if (!m_Source.kinds.empty())
        {
            // So many tries a second, by Strength: whole ones now, the rest owed.
            m_Owed += dab.seconds * dab.strength * kTriesASecond;
            const int tries = static_cast<int>(m_Owed);
            m_Owed -= static_cast<float>(tries);
            const float extent = ground.heights ? ground.heights->size : 0.0f;
            changed = PlaceInDisc(m_Source, Kind(), dab.place.x, dab.place.z, dab.size, tries, extent, m_Chance);
        }
        if (changed > 0)
        {
            m_Stroked = true;
            ShowLive();
        }
    }

    void EndStroke(const TerrainGround& ground) override
    {
        if (!m_Stroking)
        {
            return;
        }
        m_Stroking = false;
        if (m_Stroked)
        {
            ChangePlacement(Tr("Lay objects on the terrain"), ground.projectPath, m_Loaded, m_StrokeBefore, m_Source);
            m_Loaded.clear();
        }
        if (PlacementUnder(ground.object) == m_Placement && m_Placement)
        {
            m_Placement->ShowEditing(nullptr);
        }
        m_Placement = nullptr;
    }

private:
    // How many places a second a full-strength brush tries.
    static constexpr float kTriesASecond = 240.0f;

    int Kind() const { return std::clamp(m_Kind, 0, std::max(0, static_cast<int>(m_Source.kinds.size()) - 1)); }

    /// The Placement draws the stroke as it goes, without the cheaper levels.
    void ShowLive()
    {
        if (m_Placement && BakePlacement(m_Source, nullptr, m_Live))
        {
            m_Placement->ShowEditing(&m_Live);
            if (Deki::AssetManager* assets = Deki::AssetManager::Get())
            {
                assets->AdvanceEpoch();
            }
        }
    }

    /// Reads the file at `relative` unless it is the one read last and has
    /// not changed since.
    bool Load(const std::string& projectPath, const std::string& relative)
    {
        const fs::path path = fs::path(projectPath) / relative;
        std::error_code ec;
        const auto written = fs::last_write_time(path, ec);
        if (relative == m_Loaded && !ec && written == m_Written)
        {
            return true;
        }
        if (m_Stroking || m_Unsaved)
        {
            return !m_Loaded.empty();  // what is in hand is newer than the file
        }
        m_Loaded.clear();
        if (!PlacementReadBytes(path.string(), m_Bytes) ||
            !DecodePlacementSource(m_Bytes.data(), m_Bytes.size(), m_Source, m_Error))
        {
            if (m_Error.empty())
            {
                m_Error = relative + Tr(" cannot be read");
            }
            return false;
        }
        m_Loaded = relative;
        m_Written = written;
        m_Error.clear();
        return true;
    }

    /// A new .placement file, and the object under the Terrain that draws it
    /// unless `placement` is there already.
    void Create(const TerrainGround& ground, PlacementComponent* placement)
    {
        if (!ground.object)
        {
            return;
        }
        const std::string relative = NewPlacementPath(ground.projectPath, ground.object->GetName() + "-objects");
        if (!SavePlacement(ground.projectPath, relative, PlacementSource{}))
        {
            m_Error = Tr("The placement could not be saved.");
            return;
        }
        if (!placement)
        {
            auto* child = new Deki::Object("Objects");
            ground.object->AddChild(child);
            AddComponentByName(child, "Deki3D::MeshComponent");
            placement = static_cast<PlacementComponent*>(AddComponentByName(child, "DekiPlacement::PlacementComponent"));
        }
        if (!placement)
        {
            m_Error = Tr("The Placement could not be made.");
            return;
        }
        placement->placement = Deki::AssetRef<PlacementAsset>{};
        placement->placement.guid = AssetDatabase::AssetPathToGUID(relative);
        CommandHistory::Instance().MarkDirty();
        m_Loaded.clear();
        m_Error.clear();
    }

    void AddModel(const std::string& projectPath, const std::string& relative, const std::string& picked)
    {
        const std::string guid = GuidOf(picked);
        ModelGeometry model;
        if (guid.empty() || !ReadModel(projectPath, guid, model))
        {
            m_Error = picked + Tr(" is not a model");
            return;
        }
        PlacementSource after = m_Source;
        const int kind = after.AddKind(guid);
        if (kind < 0)
        {
            m_Error = Tr("There is no room for another kind.");
            return;
        }
        m_Kind = kind;
        m_Error.clear();
        ChangePlacement(Tr("Add a kind of object"), projectPath, relative, m_Bytes, after);
        m_Loaded.clear();
    }

    void ShowError()
    {
        if (!m_Error.empty())
        {
            EditorUI::Get().Hint(m_Error.c_str());
        }
    }

    std::string m_Loaded;  // the file m_Source is, relative; empty to read it again
    fs::file_time_type m_Written;
    std::vector<uint8_t> m_Bytes;
    PlacementSource m_Source;
    std::string m_Error;
    AssetPicker m_Picker;
    int m_Kind = 0;
    bool m_Unsaved = false;  // a kind's settings changed and are not in the file yet

    // A stroke: the Placement it lays into, the file as it was, and the
    // objects as they go.
    PlacementComponent* m_Placement = nullptr;
    bool m_Stroking = false;
    bool m_Stroked = false;
    std::vector<uint8_t> m_StrokeBefore;
    PlacementAsset m_Live;
    PlacementChance m_Chance;
    float m_Owed = 0.0f;
};

ObjectsBrush& TheObjectsBrush()
{
    static ObjectsBrush s_Brush;
    return s_Brush;
}

static TerrainBrushRegistrar s_ObjectsBrushRegistrar(&TheObjectsBrush());

// ---------------------------------------------------------------------------
// The tools
// ---------------------------------------------------------------------------

class PlacementCreateTool : public CliTool
{
public:
    const char* GetToolName() const override { return "placement_create"; }
    const char* GetToolDescription() const override
    {
        return "Make an empty .placement file, for a Placement's `placement` property and placement_paint. Returns its path "
               "and GUID. Overwrites a file at the path.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/placements/rocks.placement"}},
"required":["path"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path") || !args["path"].is_string())
        {
            error = "needs a path";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        std::vector<uint8_t> bytes;
        if (!EncodePlacementSource(PlacementSource{}, bytes) ||
            !PlacementWriteBytes((fs::path(context.projectPath) / relative).string(), bytes.data(), bytes.size()))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        resultJson = json{ { "path", relative }, { "guid", AssetDatabase::AssetPathToGUID(relative) } }.dump();
        return true;
    }
};

REGISTER_EDITOR(PlacementCreateTool)

class PlacementPlaceTool : public CliTool
{
public:
    const char* GetToolName() const override { return "placement_paint"; }
    const char* GetToolDescription() const override
    {
        return "Lay objects of a model in a .placement file, as the Place brush does: by chance in a disc on the "
               "ground, none nearer another than the spacing. With `remove`, takes the disc's objects out "
               "instead (of the model given, or of every kind). Places are x and z in the Terrain's own space, "
               "(0, 0) its middle. Returns how many it laid or took out, and how many there are.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative .placement file"},
"model":{"type":"string","description":"The model: its GUID or project path. A kind is added for one the file has not"},
"x":{"type":"number"},"z":{"type":"number"},
"radius":{"type":"number","description":"The disc's, in metres"},
"tries":{"type":"integer","description":"Places tried (default: enough to fill the disc)"},
"seed":{"type":"integer"},
"extent":{"type":"number","description":"The ground's side, to lay none off it (0: no edge)"},
"spacing":{"type":"number","description":"Sets the kind's: the least metres between two objects"},
"sizeMin":{"type":"number"},"sizeMax":{"type":"number"},
"randomTurn":{"type":"boolean"},
"lean":{"type":"number","description":"0 to 1: how far the kind's objects tip with the slope"},
"sink":{"type":"number","description":"How far they are set into the ground, as a share of their height"},
"blend":{"type":"number","description":"How far up them the ground reaches, as a share of their height: their feet are drawn as the ground they stand in (0: none; such a kind does not sway)"},
"farModel":{"type":"string","description":"Sets the kind's: a model drawn in its place far off (GUID or project path; empty for none)"},
"midModel":{"type":"string","description":"Sets the kind's: a lighter model with the same outline drawn in its place in between (GUID or project path; empty for none)"},
"farImpostor":{"type":"string","description":"Sets the kind's: an .impostor drawn in its place far off, in place of the far model (GUID or project path; empty for none). bake_impostor with model makes one"},
"remove":{"type":"boolean"}},
"required":["path","x","z","radius"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path") || !args["path"].is_string())
        {
            error = "needs a path";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        const std::string absolute = (fs::path(context.projectPath) / relative).string();
        PlacementSource source;
        if (!LoadPlacement(absolute, source, error))
        {
            error = relative + ": " + error;
            return false;
        }
        const float x = args.value("x", 0.0f);
        const float z = args.value("z", 0.0f);
        const float radius = args.value("radius", 0.0f);
        int kind = -1;
        if (args.contains("model") && args["model"].is_string())
        {
            const std::string guid = GuidOf(args["model"].get<std::string>());
            ModelGeometry model;
            if (guid.empty() || !ReadModel(context.projectPath, guid, model))
            {
                error = args["model"].get<std::string>() + " is not a model of the project";
                return false;
            }
            kind = args.value("remove", false) ? source.FindKind(guid) : source.AddKind(guid);
        }
        int changed = 0;
        if (args.value("remove", false))
        {
            changed = args.contains("model") && kind < 0 ? 0 : RemoveInDisc(source, x, z, radius, kind);
        }
        else
        {
            if (kind < 0)
            {
                error = "needs a model";
                return false;
            }
            PlacementSourceKind& laid = source.kinds[static_cast<size_t>(kind)];
            laid.spacing = std::max(0.01f, args.value("spacing", laid.spacing));
            laid.sizeMin = args.value("sizeMin", laid.sizeMin);
            laid.sizeMax = std::max(laid.sizeMin, args.value("sizeMax", laid.sizeMax));
            laid.randomTurn = args.value("randomTurn", laid.randomTurn);
            if (args.contains("midModel") && args["midModel"].is_string())
            {
                const std::string mid = args["midModel"].get<std::string>();
                laid.midModel = mid.empty() ? std::string() : GuidOf(mid);
                ModelGeometry midGeometry;
                if (!mid.empty() &&
                    (laid.midModel.empty() || !ReadModel(context.projectPath, laid.midModel, midGeometry)))
                {
                    error = mid + " is not a model of the project";
                    return false;
                }
            }
            if (args.contains("farModel") && args["farModel"].is_string())
            {
                const std::string far = args["farModel"].get<std::string>();
                laid.farModel = far.empty() ? std::string() : GuidOf(far);
                ModelGeometry farGeometry;
                if (!far.empty() &&
                    (laid.farModel.empty() || !ReadModel(context.projectPath, laid.farModel, farGeometry)))
                {
                    error = far + " is not a model of the project";
                    return false;
                }
            }
            if (args.contains("farImpostor") && args["farImpostor"].is_string())
            {
                const std::string cards = args["farImpostor"].get<std::string>();
                laid.farImpostor = cards.empty() ? std::string() : GuidOf(cards);
                if (!cards.empty() && (laid.farImpostor.empty() || fs::path(AssetDatabase::GUIDToAssetPath(
                                                                       laid.farImpostor)).extension() != ".impostor"))
                {
                    error = cards + " is not an impostor of the project";
                    return false;
                }
            }
            laid.lean = args.value("lean", laid.lean);
            laid.sink = args.value("sink", laid.sink);
            laid.blend = args.value("blend", laid.blend);
            // Enough tries to fill the disc: several for each object it has room for.
            const int fill = static_cast<int>(radius * radius / (laid.spacing * laid.spacing) * 30.0f) + 8;
            PlacementChance chance;
            chance.state = static_cast<uint32_t>(args.value("seed", 1));
            changed =
                PlaceInDisc(source, kind, x, z, radius, args.value("tries", fill), args.value("extent", 0.0f), chance);
        }
        std::vector<uint8_t> bytes;
        if (!EncodePlacementSource(source, bytes) || !PlacementWriteBytes(absolute, bytes.data(), bytes.size()))
        {
            error = "could not write " + relative;
            return false;
        }
        if (context.refreshAsset)
        {
            context.refreshAsset(relative);
        }
        if (Deki::AssetManager* assets = Deki::AssetManager::Get())
        {
            assets->AdvanceEpoch();
        }
        resultJson = json{ { "changed", changed }, { "objects", source.placements.size() }, { "kind", kind } }.dump();
        return true;
    }
};

REGISTER_EDITOR(PlacementPlaceTool)

class PlacementInfoTool : public CliTool
{
public:
    const char* GetToolName() const override { return "placement_info"; }
    const char* GetToolDescription() const override
    {
        return "What a .placement file holds: its kinds (model, settings, how many objects) and, from its bake, each "
               "kind's triangles at every level of detail and how far each cheaper level strays from the whole model, in "
               "the model's units (levelErrors).";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative .placement file"}},
"required":["path"]})JSON";
    }

    bool Run(const CliToolContext& context, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (!args.is_object() || !args.contains("path") || !args["path"].is_string())
        {
            error = "needs a path";
            return false;
        }
        const std::string relative = args["path"].get<std::string>();
        PlacementSource source;
        if (!LoadPlacement((fs::path(context.projectPath) / relative).string(), source, error))
        {
            error = relative + ": " + error;
            return false;
        }
        const ModelReader models = [&](const std::string& guid, ModelGeometry& out)
        { return ReadModel(context.projectPath, guid, out); };
        PlacementAsset baked;
        BakePlacement(source, &models, baked);
        json kinds = json::array();
        for (size_t k = 0; k < source.kinds.size(); ++k)
        {
            const PlacementSourceKind& kind = source.kinds[k];
            ModelGeometry model;
            const bool found = ReadModel(context.projectPath, kind.model, model);
            json triangles = json::array();
            triangles.push_back(model.indices.size() / 3);
            json errors = json::array();
            for (int level = 0; found && k < baked.KindCount() && level < kCheaperLevels; ++level)
            {
                size_t count = 0;
                for (uint32_t s = 0; s < baked.Kind(static_cast<uint32_t>(k)).submeshCount; ++s)
                {
                    count += baked.Range(static_cast<uint32_t>(k), level, s)->indexCount / 3;
                }
                if (baked.Kind(static_cast<uint32_t>(k)).submeshCount > 0)
                {
                    triangles.push_back(count);
                    errors.push_back(baked.Kind(static_cast<uint32_t>(k)).error[level]);
                }
            }
            kinds.push_back(json{ { "model", AssetDatabase::GUIDToAssetPath(kind.model) },
                                  { "guid", kind.model },
                                  { "found", found },
                                  { "objects", std::count_if(source.placements.begin(), source.placements.end(),
                                                             [&](const PlacedObject& p) { return p.kind == k; }) },
                                  { "corners", model.positions.size() / 3 },
                                  { "triangles", triangles },
                                  { "levelErrors", errors },
                                  { "spacing", kind.spacing },
                                  { "sizeMin", kind.sizeMin },
                                  { "sizeMax", kind.sizeMax },
                                  { "lean", kind.lean },
                                  { "sink", kind.sink },
                                  { "blend", kind.blend },
                                  { "farModel", AssetDatabase::GUIDToAssetPath(kind.farModel) },
                                  { "midModel", AssetDatabase::GUIDToAssetPath(kind.midModel) },
                                  { "farImpostor", AssetDatabase::GUIDToAssetPath(kind.farImpostor) } });
        }
        resultJson = json{ { "objects", source.placements.size() }, { "kinds", kinds } }.dump();
        return true;
    }
};

REGISTER_EDITOR(PlacementInfoTool)

// ---------------------------------------------------------------------------
// The bake, for the editor's cache and for each build
// ---------------------------------------------------------------------------

/// Whether the baked file at `path` is of the version this package reads.
bool PlacementCachedIsCurrent(const std::string& path)
{
    PlacementAssetHeader header;
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    return in && std::memcmp(header.magic, "DSCB", 4) == 0 && header.version == kPlacementAssetVersion;
}

/// The models a placement names, by GUID.
std::vector<std::string> ModelsOf(const std::string& absolutePath)
{
    std::vector<std::string> guids;
    PlacementSource source;
    std::string error;
    if (LoadPlacement(absolutePath, source, error))
    {
        // Its far and mid models and far impostors too: a build without them
        // draws every object whole at any distance.
        for (const PlacementSourceKind& kind : source.kinds)
        {
            for (const std::string* guid : { &kind.model, &kind.farModel, &kind.midModel, &kind.farImpostor })
            {
                if (!guid->empty())
                {
                    guids.push_back(*guid);
                }
            }
        }
    }
    return guids;
}

struct PlacementAssetRegistrar
{
    PlacementAssetRegistrar()
    {
        AssetTypeRegistry::Instance().RegisterCategory(".placement", AssetCategory::Data);
        AssetPipeline::OnStarted(
            [](AssetPipeline* pipeline)
            {
                pipeline->RegisterCacheHandler(
                    ".placement",
                    [](const AssetCacheContext& ctx)
                    {
                        if (ctx.hasCachedVersion && ctx.cacheIsFresh && PlacementCachedIsCurrent(ctx.cachePath))
                        {
                            return AssetCacheResult::Cached;
                        }
                        std::string error;
                        if (!BakePlacementFile(ctx.absolutePath, ctx.projectPath, ctx.cachePath, error))
                        {
                            DEKI_LOG_WARNING("deki-placement: %s: %s", ctx.relativePath.c_str(), error.c_str());
                            return AssetCacheResult::NotCached;
                        }
                        return AssetCacheResult::Cached;
                    });
                pipeline->RegisterExportEncoder(
                    ".placement",
                    [](const AssetExportContext& ctx)
                    {
                        std::string error;
                        if (!BakePlacementFile(ctx.absolutePath, ctx.projectPath, ctx.outPath, error))
                        {
                            *ctx.error = ctx.relativePath + ": " + error;
                            return false;
                        }
                        return true;
                    });
                // A build ships the models with it.
                pipeline->RegisterDependencyReporter(".placement", [](const std::string& absolutePath, AssetPipeline*)
                                                     { return ModelsOf(absolutePath); });
                // Its models' cheaper levels are baked into it.
                pipeline->RegisterSourceFilesReporter(
                    ".placement",
                    [](const std::string& absolutePath)
                    {
                        std::vector<std::string> files;
                        const std::string projectPath = EditorApplication::Get().GetProjectPath();
                        for (const std::string& guid : ModelsOf(absolutePath))
                        {
                            const std::string relative = AssetDatabase::GUIDToAssetPath(guid);
                            if (!relative.empty())
                            {
                                files.push_back((fs::path(projectPath) / relative).string());
                            }
                        }
                        return files;
                    });
            });
    }
};

static PlacementAssetRegistrar s_PlacementAssetRegistrar;

}  // namespace

}  // namespace DekiEditor

#endif  // DEKI_EDITOR
