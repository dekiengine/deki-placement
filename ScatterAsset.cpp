#include "ScatterAsset.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision

#include <deki/LogSystem.h>
#include <deki/providers/FileSystem.h>
#include <deki/providers/IFileSystem.h>

#include <cstring>
#include <type_traits>

namespace DekiScatter
{

namespace
{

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

bool ScatterAsset::Fail(const char* why)
{
    DEKI_LOG_ERROR("deki-scatter: %s", why);
    Clear();
    return false;
}

void ScatterAsset::Clear()
{
    m_Kinds.Reset();
    m_Placements.Reset();
    m_Ranges.Reset();
    m_Indices.Reset();
    m_Revision = Deki3D::NextRevision();
}

bool ScatterAsset::Sound() const
{
    for (uint32_t k = 0; k < KindCount(); ++k)
    {
        const ScatterKind& kind = m_Kinds[k];
        const uint64_t ranges = static_cast<uint64_t>(kind.submeshCount) * kCheaperLevels;
        if (kind.model[kGuidChars - 1] != 0 || kind.firstRange + ranges > m_Ranges.Count())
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

bool ScatterAsset::Adopt(const ScatterKind* kinds, uint32_t kindCount, const ScatterPlacement* placements,
                         uint32_t placementCount, const ScatterRange* ranges, uint32_t rangeCount,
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
        return Fail("no memory for the scatter");
    }
    if (!Sound())
    {
        return Fail("the scatter does not fit together");
    }
    m_Revision = Deki3D::NextRevision();
    return true;
}

const ScatterRange* ScatterAsset::Range(uint32_t kind, int level, uint32_t submesh) const
{
    if (kind >= KindCount() || level < 0 || level >= kCheaperLevels || submesh >= m_Kinds[kind].submeshCount)
    {
        return nullptr;
    }
    const ScatterKind& of = m_Kinds[kind];
    return &m_Ranges[of.firstRange + static_cast<uint32_t>(level) * of.submeshCount + submesh];
}

bool ScatterAsset::Encode(Deki::Buffer<uint8_t>& out) const
{
    ScatterAssetHeader header;
    std::memcpy(header.magic, "DSCB", 4);
    header.version = kScatterAssetVersion;
    header.kindCount = KindCount();
    header.placementCount = PlacementCount();
    header.rangeCount = static_cast<uint32_t>(m_Ranges.Count());
    header.indexCount = IndexCount();
    const size_t kinds = m_Kinds.Count() * sizeof(ScatterKind);
    const size_t placements = m_Placements.Count() * sizeof(ScatterPlacement);
    const size_t ranges = m_Ranges.Count() * sizeof(ScatterRange);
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

bool ScatterAsset::LoadFromMemory(const uint8_t* data, size_t size)
{
    Clear();
    ScatterAssetHeader header;
    if (!data || size < sizeof(header))
    {
        return Fail("the file is too short");
    }
    std::memcpy(&header, data, sizeof(header));
    if (std::memcmp(header.magic, "DSCB", 4) != 0 || header.version != kScatterAssetVersion)
    {
        return Fail("not a baked scatter of this version");
    }
    const uint64_t bytes = sizeof(header) + static_cast<uint64_t>(header.kindCount) * sizeof(ScatterKind) +
                           static_cast<uint64_t>(header.placementCount) * sizeof(ScatterPlacement) +
                           static_cast<uint64_t>(header.rangeCount) * sizeof(ScatterRange) +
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
    if (!take(m_Kinds, header.kindCount) || !take(m_Placements, header.placementCount) ||
        !take(m_Ranges, header.rangeCount) || !take(m_Indices, header.indexCount))
    {
        return Fail("no memory for the scatter");
    }
    if (!Sound())
    {
        return Fail("the scatter does not fit together");
    }
    m_Revision = Deki3D::NextRevision();
    return true;
}

bool ScatterAsset::LoadFromFile(const char* path)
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

}  // namespace DekiScatter
