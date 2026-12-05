#include "PlacementAsset.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision

#include <deki/LogSystem.h>
#include <deki/providers/FileSystem.h>
#include <deki/providers/IFileSystem.h>

#include <cstring>
#include <type_traits>

namespace DekiPlacement
{

namespace
{

/// A kind as version 1 wrote it, before far models.
struct PlacementKindV1
{
    char model[kGuidChars] = {};
    float lean = 0.0f;
    float sink = 0.0f;
    uint32_t firstRange = 0;
    uint32_t submeshCount = 0;
};

/// `count` of T from `from` into `to`. False without the memory.
template <typename T>
bool CopyInto(Deki::Buffer<T>& to, const T* from, uint32_t count)
{
    to.Reset();
    if (count == 0)
    {
        return true;
    }
    if (!from || !to.Allocate(count, Deki::Memory::External))
    {
        return false;
    }
    std::memcpy(to.Data(), from, static_cast<size_t>(count) * sizeof(T));
    return true;
}

}  // namespace

bool PlacementAsset::Fail(const char* why)
{
    DEKI_LOG_ERROR("deki-placement: %s", why);
    Clear();
    return false;
}

void PlacementAsset::Clear()
{
    m_Kinds.Reset();
    m_Placements.Reset();
    m_Ranges.Reset();
    m_Indices.Reset();
    m_Revision = Deki3D::NextRevision();
}

bool PlacementAsset::Sound() const
{
    for (uint32_t k = 0; k < KindCount(); ++k)
    {
        const PlacementKind& kind = m_Kinds[k];
        const uint64_t ranges = static_cast<uint64_t>(kind.submeshCount) * kCheaperLevels;
        if (kind.model[kGuidChars - 1] != 0 || kind.farModel[kGuidChars - 1] != 0 ||
            kind.midModel[kGuidChars - 1] != 0 || kind.farImpostor[kGuidChars - 1] != 0 ||
            kind.firstRange + ranges > m_Ranges.Count())
        {
            return false;
        }
    }
    for (size_t r = 0; r < m_Ranges.Count(); ++r)
    {
        if (static_cast<uint64_t>(m_Ranges[r].firstIndex) + m_Ranges[r].indexCount > m_Indices.Count() ||
            m_Ranges[r].indexCount % 3 != 0)
        {
            return false;
        }
    }
    for (uint32_t p = 0; p < PlacementCount(); ++p)
    {
        if (m_Placements[p].kind >= KindCount())
        {
            return false;
        }
    }
    return true;
}

bool PlacementAsset::Adopt(const PlacementKind* kinds, uint32_t kindCount, const PlacedObject* placements,
                         uint32_t placementCount, const PlacementRange* ranges, uint32_t rangeCount,
                         const uint32_t* indices, uint32_t indexCount)
{
    Clear();
    if (kindCount > static_cast<uint32_t>(kMaxKinds))
    {
        return Fail("too many kinds");
    }
    if (!CopyInto(m_Kinds, kinds, kindCount) || !CopyInto(m_Placements, placements, placementCount) ||
        !CopyInto(m_Ranges, ranges, rangeCount) || !CopyInto(m_Indices, indices, indexCount))
    {
        return Fail("no memory for the placement");
    }
    if (!Sound())
    {
        return Fail("the placement does not fit together");
    }
    m_Revision = Deki3D::NextRevision();
    return true;
}

const PlacementRange* PlacementAsset::Range(uint32_t kind, int level, uint32_t submesh) const
{
    if (kind >= KindCount() || level < 0 || level >= kCheaperLevels || submesh >= m_Kinds[kind].submeshCount)
    {
        return nullptr;
    }
    const PlacementKind& of = m_Kinds[kind];
    return &m_Ranges[of.firstRange + static_cast<uint32_t>(level) * of.submeshCount + submesh];
}

bool PlacementAsset::Encode(Deki::Buffer<uint8_t>& out) const
{
    PlacementAssetHeader header;
    std::memcpy(header.magic, "DSCB", 4);
    header.version = kPlacementAssetVersion;
    header.kindCount = KindCount();
    header.placementCount = PlacementCount();
    header.rangeCount = static_cast<uint32_t>(m_Ranges.Count());
    header.indexCount = IndexCount();
    const size_t kinds = m_Kinds.Count() * sizeof(PlacementKind);
    const size_t placements = m_Placements.Count() * sizeof(PlacedObject);
    const size_t ranges = m_Ranges.Count() * sizeof(PlacementRange);
    const size_t indices = m_Indices.Count() * sizeof(uint32_t);
    if (!out.Allocate(sizeof(header) + kinds + placements + ranges + indices, Deki::Memory::External))
    {
        return false;
    }
    uint8_t* at = out.Data();
    const auto put = [&](const void* from, size_t bytes)
    {
        if (bytes > 0)
        {
            std::memcpy(at, from, bytes);
            at += bytes;
        }
    };
    put(&header, sizeof(header));
    put(m_Kinds.Data(), kinds);
    put(m_Placements.Data(), placements);
    put(m_Ranges.Data(), ranges);
    put(m_Indices.Data(), indices);
    return true;
}

bool PlacementAsset::LoadFromMemory(const uint8_t* data, size_t size)
{
    Clear();
    PlacementAssetHeader header;
    if (!data || size < sizeof(header))
    {
        return Fail("the file is too short");
    }
    std::memcpy(&header, data, sizeof(header));
    if (std::memcmp(header.magic, "DSCB", 4) != 0 || header.version < 1 || header.version > kPlacementAssetVersion)
    {
        return Fail("not a baked placement of this version");
    }
    // Version 1: kinds without far models; 2: without mid models; 3 and 4:
    // without far impostors; 5: without blend.
    const bool first = header.version == 1;
    const size_t unblended = sizeof(PlacementKind) - sizeof(float);
    const size_t kindBytes = first                 ? sizeof(PlacementKindV1)
                             : header.version == 2 ? unblended - 2 * kGuidChars
                             : header.version < 5  ? unblended - kGuidChars
                             : header.version == 5 ? unblended
                                                   : sizeof(PlacementKind);
    const uint64_t bytes = sizeof(header) + static_cast<uint64_t>(header.kindCount) * kindBytes +
                           static_cast<uint64_t>(header.placementCount) * sizeof(PlacedObject) +
                           static_cast<uint64_t>(header.rangeCount) * sizeof(PlacementRange) +
                           static_cast<uint64_t>(header.indexCount) * sizeof(uint32_t);
    if (header.kindCount > static_cast<uint32_t>(kMaxKinds) || bytes != size)
    {
        return Fail("the file is not the size it says");
    }
    const uint8_t* at = data + sizeof(header);
    const auto take = [&](auto& into, uint32_t count)
    {
        using T = std::remove_reference_t<decltype(into[0])>;
        // Read through a copy: the file's bytes are not aligned for T.
        if (count > 0 && !into.Allocate(count, Deki::Memory::External))
        {
            return false;
        }
        if (count > 0)
        {
            std::memcpy(into.Data(), at, static_cast<size_t>(count) * sizeof(T));
        }
        at += static_cast<size_t>(count) * sizeof(T);
        return true;
    };
    bool kindsTaken = false;
    if (first)
    {
        kindsTaken = header.kindCount == 0 || m_Kinds.Allocate(header.kindCount, Deki::Memory::External);
        for (uint32_t k = 0; kindsTaken && k < header.kindCount; ++k)
        {
            PlacementKindV1 old;
            std::memcpy(&old, at, sizeof(old));
            at += sizeof(old);
            PlacementKind& kind = m_Kinds[k];
            kind = PlacementKind{};
            std::memcpy(kind.model, old.model, sizeof(kind.model));
            kind.lean = old.lean;
            kind.sink = old.sink;
            kind.firstRange = old.firstRange;
            kind.submeshCount = old.submeshCount;
        }
    }
    else
    {
        kindsTaken = header.kindCount == 0 || m_Kinds.Allocate(header.kindCount, Deki::Memory::External);
        for (uint32_t k = 0; kindsTaken && k < header.kindCount; ++k)
        {
            PlacementKind& kind = m_Kinds[k];
            kind = PlacementKind{};
            std::memcpy(&kind, at, kindBytes);
            at += kindBytes;
        }
    }
    if (!kindsTaken || !take(m_Placements, header.placementCount) || !take(m_Ranges, header.rangeCount) ||
        !take(m_Indices, header.indexCount))
    {
        return Fail("no memory for the placement");
    }
    if (!Sound())
    {
        return Fail("the placement does not fit together");
    }
    m_Revision = Deki3D::NextRevision();
    return true;
}

bool PlacementAsset::LoadFromFile(const char* path)
{
    Clear();
    Deki::IFileSystem* files = Deki::FileSystem::GetFileSystemForPath(path);
    Deki::IFileSystem::FileHandle file =
        files ? files->OpenFile(path, Deki::IFileSystem::OpenMode::ReadBinary) : nullptr;
    if (!file)
    {
        return Fail("cannot open the file");
    }
    const long length = files->GetFileSize(file);
    const size_t size = length > 0 ? static_cast<size_t>(length) : 0;
    Deki::Buffer<uint8_t> bytes;
    const bool loaded =
        size > 0 && bytes.Allocate(size, Deki::Memory::External) && files->ReadFile(file, bytes.Data(), size) == size;
    files->CloseFile(file);
    return loaded ? LoadFromMemory(bytes.Data(), size) : Fail("cannot read the file");
}

}  // namespace DekiPlacement
