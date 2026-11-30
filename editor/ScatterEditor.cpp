// Scatters in the editor: the .scatter asset type and its bake, the Objects
// brush in the Terrain's Brushes row, and the `scatter_*` tools.
//
// The brush is the Terrain's guest (deki-terrain's TerrainBrush.h): the
// Terrain finds the ground under the mouse and tells the brush where each
// dab lands. A dab lays objects of the chosen kind by chance in the brush's
// ring, none nearer another than the kind's Spacing; with Shift it takes
// objects out. While a stroke lasts the Scatter draws the objects as they
// are laid; when it ends the file is saved and baked, the whole stroke one
// step of Undo.
//
// A .scatter file is what is authored (ScatterSource.h). The editor bakes it
// into what a game loads (ScatterAsset.h): into the asset cache for its own
// views, and per target when a build is exported. Its models are part of
// what it is baked from, so importing one again bakes it again.
#ifdef DEKI_EDITOR

#include "ScatterSource.h"

#include "../ScatterAsset.h"
#include "../ScatterComponent.h"

#include "deki-3d/MeshAsset.h"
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
using namespace DekiScatter;

class ScatterAssetType : public AssetTypeEditor
{
public:
    const char* GetTypeName() const override { return ScatterAsset::kAssetTypeName; }
    const char* GetDisplayName() const override { return TrMark("Scatter"); }
    std::vector<std::string> GetExtensions() const override { return { ".scatter" }; }
};

REGISTER_EDITOR(ScatterAssetType)

bool ScatterReadBytes(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool ScatterWriteBytes(const std::string& path, const uint8_t* data, size_t size)
{
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(out);
}

bool LoadScatter(const std::string& absolutePath, ScatterSource& out, std::string& error)
{
    std::vector<uint8_t> bytes;
    if (!ScatterReadBytes(absolutePath, bytes))
    {
        error = "cannot read " + absolutePath;
        return false;
    }
    return DecodeScatterSource(bytes.data(), bytes.size(), out, error);
}

/// A model as the editor compiled it, from the asset cache, for its cheaper
/// levels: the same corners in the same order a game loads.
bool ReadModel(const std::string& projectPath, const std::string& guid, ModelGeometry& out)
{
    std::vector<uint8_t> bytes;
    Deki3D::MeshAsset model;
    if (guid.empty() || !ScatterReadBytes(GetCachePath(projectPath, guid), bytes) ||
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
        out.submeshes.push_back(ScatterRange{ mesh.submeshes[s].firstIndex, mesh.submeshes[s].indexCount });
    }
    return true;
}

/// Bakes the .scatter at `sourcePath` into what a game loads, at `outPath`.
bool BakeScatterFile(const std::string& sourcePath, const std::string& projectPath, const std::string& outPath,
                     std::string& error)
{
    ScatterSource source;
    if (!LoadScatter(sourcePath, source, error))
    {
        return false;
    }
    const ModelReader models = [&](const std::string& guid, ModelGeometry& out)
    { return ReadModel(projectPath, guid, out); };
    ScatterAsset baked;
    Deki::Buffer<uint8_t> bytes;
    if (!BakeScatter(source, &models, baked) || !baked.Encode(bytes) ||
        !ScatterWriteBytes(outPath, bytes.Data(), bytes.Count()))
    {
        error = "the scatter could not be baked";
        return false;
    }
    return true;
}

/// Saves `source` at `relative` in the project and has the editor bake it
/// and show it again.
bool SaveScatter(const std::string& projectPath, const std::string& relative, const ScatterSource& source)
{
    std::vector<uint8_t> bytes;
    if (!EncodeScatterSource(source, bytes) ||
        !ScatterWriteBytes((fs::path(projectPath) / relative).string(), bytes.data(), bytes.size()))
    {
        DEKI_LOG_ERROR("deki-scatter: %s could not be saved", relative.c_str());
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

/// One change to a .scatter file, as its bytes before and after: undone by
/// writing the old ones back.
class ScatterFileCommand : public Command
{
public:
    ScatterFileCommand(std::string description, std::string projectPath, std::string relative,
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
        ScatterSource source;
        std::string error;
        if (DecodeScatterSource(bytes.data(), bytes.size(), source, error))
        {
            SaveScatter(m_ProjectPath, m_Relative, source);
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
void ChangeScatter(const char* description, const std::string& projectPath, const std::string& relative,
                   const std::vector<uint8_t>& before, const ScatterSource& after)
{
    std::vector<uint8_t> bytes;
    if (!EncodeScatterSource(after, bytes))
    {
        return;
    }
    CommandHistory::Instance().Execute(
        std::make_unique<ScatterFileCommand>(description, projectPath, relative, before, std::move(bytes)));
}

/// A free name for a new scatter under assets/scatters.
std::string NewScatterPath(const std::string& projectPath, const std::string& name)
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
        const std::string relative = "assets/scatters/" + base + (n == 0 ? "" : "-" + std::to_string(n)) + ".scatter";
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

/// The first Scatter among the children of `object`, or null.
ScatterComponent* ScatterUnder(Deki::Object* object)
{
    if (!object)
    {
        return nullptr;
    }
    for (Deki::Object* child : object->GetChildren())
    {
        if (ScatterComponent* found = child->GetComponent<ScatterComponent>())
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
    const char* Name() const override { return Tr("Objects"); }

    void DrawSettings(const TerrainGround& ground) override
    {
        auto& ui = EditorUI::Get();
        ScatterComponent* scatter = ScatterUnder(ground.object);
        if (!scatter || !scatter->scatter.HasGuid())
        {
            if (ui.ActionButton(TrLabel("New Objects")))
            {
                Create(ground, scatter);
            }
            ui.Hint(Tr("Makes a .scatter file in assets/scatters and, under the Terrain, the object that draws "
                       "it."));
            ShowError();
            return;
        }
        const std::string relative = AssetDatabase::GUIDToAssetPath(scatter->scatter.guid);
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
            ScatterSource after = m_Source;
            after.RemoveKind(remove);
            ChangeScatter(Tr("Remove a kind of object"), ground.projectPath, relative, m_Bytes, after);
            m_Loaded.clear();
            return;
        }
        if (m_Source.kinds.size() < static_cast<size_t>(kMaxKinds) && ui.ActionButton(TrLabel("Add Model")))
        {
            std::string picked;
            m_Picker.Open("scatterModel", {}, AssetFilterType::All, picked, Deki3D::MeshAsset::kAssetTypeName);
        }
        std::string picked;
        if (m_Picker.Draw("scatterModel", picked) && !picked.empty())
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
        ScatterSourceKind& kind = m_Source.kinds[static_cast<size_t>(Kind())];
        bool changed = false;
        changed |= ui.SliderField(Tr("Spacing"), &kind.spacing, 0.2f, 50.0f);
        changed |= ui.SliderField(Tr("Smallest"), &kind.sizeMin, 0.05f, 10.0f);
        changed |= ui.SliderField(Tr("Largest"), &kind.sizeMax, 0.05f, 10.0f);
        changed |= ui.Checkbox(Tr("Random Turn"), &kind.randomTurn);
        changed |= ui.SliderField(Tr("Lean"), &kind.lean, 0.0f, 1.0f);
        changed |= ui.SliderField(Tr("Sink"), &kind.sink, 0.0f, 0.5f);
        kind.sizeMax = std::max(kind.sizeMax, kind.sizeMin);
        m_Unsaved |= changed;
        if (m_Unsaved && !ui.IsMouseDown(0) && !m_Stroking)
        {
            m_Unsaved = false;
            ChangeScatter(Tr("Change a kind of object"), ground.projectPath, relative, m_Bytes, m_Source);
            m_Loaded.clear();
        }
        ui.ValueText((std::to_string(m_Source.placements.size()) + " " + Tr("objects")).c_str());
        ui.Hint(Tr("Drag over the ground to lay objects of the marked kind, none nearer another than Spacing; "
                   "Strength is how fast. With Shift, takes out every object under the brush. Lean tips an object "
                   "with the slope it is on, as a rock lies; Sink sets it into the ground."));
        ShowError();
    }

    void BeginStroke(const TerrainGround& ground) override
    {
        m_Scatter = ScatterUnder(ground.object);
        m_Stroking = false;
        if (!m_Scatter || m_Loaded.empty())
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
        if (!m_Stroking || ScatterUnder(ground.object) != m_Scatter)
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
            ChangeScatter(Tr("Lay objects on the terrain"), ground.projectPath, m_Loaded, m_StrokeBefore, m_Source);
            m_Loaded.clear();
        }
        if (ScatterUnder(ground.object) == m_Scatter && m_Scatter)
        {
            m_Scatter->ShowEditing(nullptr);
        }
        m_Scatter = nullptr;
    }

private:
    // How many places a second a full-strength brush tries.
    static constexpr float kTriesASecond = 240.0f;

    int Kind() const { return std::clamp(m_Kind, 0, std::max(0, static_cast<int>(m_Source.kinds.size()) - 1)); }

    /// The Scatter draws the stroke as it goes, without the cheaper levels.
    void ShowLive()
    {
        if (m_Scatter && BakeScatter(m_Source, nullptr, m_Live))
        {
            m_Scatter->ShowEditing(&m_Live);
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
        if (!ScatterReadBytes(path.string(), m_Bytes) ||
            !DecodeScatterSource(m_Bytes.data(), m_Bytes.size(), m_Source, m_Error))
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

    /// A new .scatter file, and the object under the Terrain that draws it
    /// unless `scatter` is there already.
    void Create(const TerrainGround& ground, ScatterComponent* scatter)
    {
        if (!ground.object)
        {
            return;
        }
        const std::string relative = NewScatterPath(ground.projectPath, ground.object->GetName() + "-objects");
        if (!SaveScatter(ground.projectPath, relative, ScatterSource{}))
        {
            m_Error = Tr("The scatter could not be saved.");
            return;
        }
        if (!scatter)
        {
            auto* child = new Deki::Object("Objects");
            ground.object->AddChild(child);
            AddComponentByName(child, "Deki3D::MeshComponent");
            scatter = static_cast<ScatterComponent*>(AddComponentByName(child, "DekiScatter::ScatterComponent"));
        }
        if (!scatter)
        {
            m_Error = Tr("The Scatter could not be made.");
            return;
        }
        scatter->scatter = Deki::AssetRef<ScatterAsset>{};
        scatter->scatter.guid = AssetDatabase::AssetPathToGUID(relative);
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
        ScatterSource after = m_Source;
        const int kind = after.AddKind(guid);
        if (kind < 0)
        {
            m_Error = Tr("There is no room for another kind.");
            return;
        }
        m_Kind = kind;
        m_Error.clear();
        ChangeScatter(Tr("Add a kind of object"), projectPath, relative, m_Bytes, after);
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
    ScatterSource m_Source;
    std::string m_Error;
    AssetPicker m_Picker;
    int m_Kind = 0;
    bool m_Unsaved = false;  // a kind's settings changed and are not in the file yet

    // A stroke: the Scatter it lays into, the file as it was, and the
    // objects as they go.
    ScatterComponent* m_Scatter = nullptr;
    bool m_Stroking = false;
    bool m_Stroked = false;
    std::vector<uint8_t> m_StrokeBefore;
    ScatterAsset m_Live;
    ScatterChance m_Chance;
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

class ScatterCreateTool : public CliTool
{
public:
    const char* GetToolName() const override { return "scatter_create"; }
    const char* GetToolDescription() const override
    {
        return "Make an empty .scatter file, for a Scatter's `scatter` property and scatter_place. Returns its path "
               "and GUID. Overwrites a file at the path.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative, e.g. assets/scatters/rocks.scatter"}},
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
        if (!EncodeScatterSource(ScatterSource{}, bytes) ||
            !ScatterWriteBytes((fs::path(context.projectPath) / relative).string(), bytes.data(), bytes.size()))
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

REGISTER_EDITOR(ScatterCreateTool)

class ScatterPlaceTool : public CliTool
{
public:
    const char* GetToolName() const override { return "scatter_place"; }
    const char* GetToolDescription() const override
    {
        return "Lay objects of a model in a .scatter file, as the Objects brush does: by chance in a disc on the "
               "ground, none nearer another than the spacing. With `remove`, takes the disc's objects out "
               "instead (of the model given, or of every kind). Places are x and z in the Terrain's own space, "
               "(0, 0) its middle. Returns how many it laid or took out, and how many there are.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative .scatter file"},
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
        ScatterSource source;
        if (!LoadScatter(absolute, source, error))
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
            ScatterSourceKind& laid = source.kinds[static_cast<size_t>(kind)];
            laid.spacing = std::max(0.01f, args.value("spacing", laid.spacing));
            laid.sizeMin = args.value("sizeMin", laid.sizeMin);
            laid.sizeMax = std::max(laid.sizeMin, args.value("sizeMax", laid.sizeMax));
            laid.randomTurn = args.value("randomTurn", laid.randomTurn);
            laid.lean = args.value("lean", laid.lean);
            laid.sink = args.value("sink", laid.sink);
            // Enough tries to fill the disc: several for each object it has room for.
            const int fill = static_cast<int>(radius * radius / (laid.spacing * laid.spacing) * 30.0f) + 8;
            ScatterChance chance;
            chance.state = static_cast<uint32_t>(args.value("seed", 1));
            changed =
                PlaceInDisc(source, kind, x, z, radius, args.value("tries", fill), args.value("extent", 0.0f), chance);
        }
        std::vector<uint8_t> bytes;
        if (!EncodeScatterSource(source, bytes) || !ScatterWriteBytes(absolute, bytes.data(), bytes.size()))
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

REGISTER_EDITOR(ScatterPlaceTool)

class ScatterInfoTool : public CliTool
{
public:
    const char* GetToolName() const override { return "scatter_info"; }
    const char* GetToolDescription() const override
    {
        return "What a .scatter file holds: its kinds (model, settings, how many objects) and, from its bake, each "
               "kind's triangles at every level of detail.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"Project-relative .scatter file"}},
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
        ScatterSource source;
        if (!LoadScatter((fs::path(context.projectPath) / relative).string(), source, error))
        {
            error = relative + ": " + error;
            return false;
        }
        const ModelReader models = [&](const std::string& guid, ModelGeometry& out)
        { return ReadModel(context.projectPath, guid, out); };
        ScatterAsset baked;
        BakeScatter(source, &models, baked);
        json kinds = json::array();
        for (size_t k = 0; k < source.kinds.size(); ++k)
        {
            const ScatterSourceKind& kind = source.kinds[k];
            ModelGeometry model;
            const bool found = ReadModel(context.projectPath, kind.model, model);
            json triangles = json::array();
            triangles.push_back(model.indices.size() / 3);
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
                }
            }
            kinds.push_back(json{ { "model", AssetDatabase::GUIDToAssetPath(kind.model) },
                                  { "guid", kind.model },
                                  { "found", found },
                                  { "objects", std::count_if(source.placements.begin(), source.placements.end(),
                                                             [&](const ScatterPlacement& p) { return p.kind == k; }) },
                                  { "corners", model.positions.size() / 3 },
                                  { "triangles", triangles },
                                  { "spacing", kind.spacing },
                                  { "sizeMin", kind.sizeMin },
                                  { "sizeMax", kind.sizeMax },
                                  { "lean", kind.lean },
                                  { "sink", kind.sink } });
        }
        resultJson = json{ { "objects", source.placements.size() }, { "kinds", kinds } }.dump();
        return true;
    }
};

REGISTER_EDITOR(ScatterInfoTool)

// ---------------------------------------------------------------------------
// The bake, for the editor's cache and for each build
// ---------------------------------------------------------------------------

/// Whether the baked file at `path` is of the version this package reads.
bool ScatterCachedIsCurrent(const std::string& path)
{
    ScatterAssetHeader header;
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    return in && std::memcmp(header.magic, "DSCB", 4) == 0 && header.version == kScatterAssetVersion;
}

/// The models a scatter names, by GUID.
std::vector<std::string> ModelsOf(const std::string& absolutePath)
{
    std::vector<std::string> guids;
    ScatterSource source;
    std::string error;
    if (LoadScatter(absolutePath, source, error))
    {
        for (const ScatterSourceKind& kind : source.kinds)
        {
            guids.push_back(kind.model);
        }
    }
    return guids;
}

struct ScatterAssetRegistrar
{
    ScatterAssetRegistrar()
    {
        AssetTypeRegistry::Instance().RegisterCategory(".scatter", AssetCategory::Data);
        AssetPipeline::OnStarted(
            [](AssetPipeline* pipeline)
            {
                pipeline->RegisterCacheHandler(
                    ".scatter",
                    [](const AssetCacheContext& ctx)
                    {
                        if (ctx.hasCachedVersion && ctx.cacheIsFresh && ScatterCachedIsCurrent(ctx.cachePath))
                        {
                            return AssetCacheResult::Cached;
                        }
                        std::string error;
                        if (!BakeScatterFile(ctx.absolutePath, ctx.projectPath, ctx.cachePath, error))
                        {
                            DEKI_LOG_WARNING("deki-scatter: %s: %s", ctx.relativePath.c_str(), error.c_str());
                            return AssetCacheResult::NotCached;
                        }
                        return AssetCacheResult::Cached;
                    });
                pipeline->RegisterExportEncoder(
                    ".scatter",
                    [](const AssetExportContext& ctx)
                    {
                        std::string error;
                        if (!BakeScatterFile(ctx.absolutePath, ctx.projectPath, ctx.outPath, error))
                        {
                            *ctx.error = ctx.relativePath + ": " + error;
                            return false;
                        }
                        return true;
                    });
                // A build ships the models with it.
                pipeline->RegisterDependencyReporter(".scatter", [](const std::string& absolutePath, AssetPipeline*)
                                                     { return ModelsOf(absolutePath); });
                // Its models' cheaper levels are baked into it.
                pipeline->RegisterSourceFilesReporter(
                    ".scatter",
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

static ScatterAssetRegistrar s_ScatterAssetRegistrar;

}  // namespace

}  // namespace DekiEditor

#endif  // DEKI_EDITOR
