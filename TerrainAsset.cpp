#include "TerrainAsset.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision

#include <deki/LogSystem.h>
#include <deki/providers/FileSystem.h>
#include <deki/providers/IFileSystem.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace DekiTerrain
{

namespace
{

static_assert(std::is_trivially_copyable_v<Deki3D::VertexPNTC>, "vertices are stored as they are in memory");
static_assert(std::is_trivially_copyable_v<TerrainChunk>, "pieces are stored as they are in memory");

constexpr size_t Aligned(size_t bytes)
{
    return (bytes + 3u) & ~static_cast<size_t>(3u);
}

uint8_t ShiftOf(int32_t side)
{
    uint8_t shift = 0;
    while ((1 << shift) < side)
    {
        ++shift;
    }
    return shift;
}

/// Reads parts of the file in order.
class Reader
{
public:
    Reader(const uint8_t* data, size_t size)
        : m_Data(data),
          m_Size(size)
    {
    }

    bool Read(void* out, size_t bytes)
    {
        if (m_At + bytes > m_Size)
        {
            return false;
        }
        std::memcpy(out, m_Data + m_At, bytes);
        m_At = Aligned(m_At + bytes);
        return true;
    }

private:
    const uint8_t* m_Data;
    size_t m_Size;
    size_t m_At = 0;
};

/// Writes parts of the file in order.
class Writer
{
public:
    explicit Writer(Deki::Buffer<uint8_t>& out)
        : m_Out(out)
    {
    }

    /// The bytes the parts take, before Write.
    void Count(size_t bytes) { m_Total = Aligned(m_Total + bytes); }
    bool Start() { return m_Out.Allocate(m_Total, Deki::Memory::External); }
    void Write(const void* data, size_t bytes)
    {
        std::memcpy(m_Out.Data() + m_At, data, bytes);
        std::memset(m_Out.Data() + m_At + bytes, 0, Aligned(bytes) - bytes);
        m_At = Aligned(m_At + bytes);
    }

private:
    Deki::Buffer<uint8_t>& m_Out;
    size_t m_Total = 0;
    size_t m_At = 0;
};

}  // namespace

bool TerrainAsset::CopyImage(const Image& from, Image& to)
{
    to.header = from.header;
    if (from.pixels.Count() == 0)
    {
        return true;
    }
    if (!to.pixels.Allocate(from.pixels.Count(), Deki::Memory::External))
    {
        return false;
    }
    std::memcpy(to.pixels.Data(), from.pixels.Data(), from.pixels.Count());
    return true;
}

bool TerrainAsset::Fail(const char* why)
{
    DEKI_LOG_WARNING("TerrainAsset: %s", why);
    Clear();
    return false;
}

void TerrainAsset::Clear()
{
    m_Mesh = TerrainMesh{};
    m_Heights = TerrainHeights{};
    m_Map = Image{};
    m_Grain = Image{};
    m_Holes = Image{};
    m_Index = Image{};
    m_GrainArray = Image{};
    MakeTextures();
}

void TerrainAsset::MakeTextures()
{
    const auto make = [](const Image& image, Deki3D::Texture3D& texture)
    {
        texture = Deki3D::Texture3D{};
        if (image.pixels.Count() == 0 || image.header.width <= 0 || image.header.height <= 0)
        {
            return;
        }
        texture.pixels = image.pixels.Data();
        texture.format = static_cast<Deki3D::TexelFormat>(image.header.format);
        texture.width = static_cast<uint16_t>(image.header.width);
        texture.height = static_cast<uint16_t>(image.header.height);
        texture.widthShift = ShiftOf(image.header.width);
        texture.heightShift = ShiftOf(image.header.height);
        texture.filter = Deki::TextureFilter::Trilinear;
        texture.mipLevels = std::max<uint8_t>(image.header.levels, 1);
        texture.revision = Deki3D::NextRevision();
    };
    make(m_Map, m_MapTexture);
    make(m_Grain, m_GrainTexture);
    make(m_Holes, m_HolesTexture);
    // Its edge read between texels, without mipmaps: the alpha test cuts
    // where it crosses half way.
    if (m_HolesTexture.Valid())
    {
        m_HolesTexture.filter = Deki::TextureFilter::Bilinear;
    }
    // Numbers, read texel by texel.
    make(m_Index, m_IndexTexture);
    if (m_IndexTexture.Valid())
    {
        m_IndexTexture.filter = Deki::TextureFilter::Point;
    }
    // A layer an image, kGroundPhotoSide a side, as many as the layers.
    make(m_GrainArray, m_GrainArrayTexture);
    if (m_GrainArrayTexture.Valid() && m_LayerCount > 0)
    {
        m_GrainArrayTexture.height = static_cast<uint16_t>(kGroundPhotoSide);
        m_GrainArrayTexture.heightShift = ShiftOf(kGroundPhotoSide);
        m_GrainArrayTexture.layers = static_cast<uint16_t>(m_LayerCount);
    }
    m_Revision = Deki3D::NextRevision();
}

void TerrainAsset::Adopt(TerrainMesh&& mesh, TerrainHeights&& heights, float height, int32_t layerCount,
                         Deki::Buffer<uint8_t>&& map, Deki::Buffer<uint8_t>&& grain)
{
    m_Mesh = std::move(mesh);
    m_Heights = std::move(heights);
    m_Height = height;
    m_LayerCount = std::clamp(layerCount, 1, kMaxTerrainLayers);

    m_Map = Image{};
    m_Map.header.width = kGroundMapWidth;
    m_Map.header.height = kGroundMapHeight;
    m_Map.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
    m_Map.header.bytes = static_cast<uint32_t>(map.Count());
    m_Map.pixels = std::move(map);

    m_Grain = Image{};
    if (grain.Count() == static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide * 4)
    {
        m_Grain.header.width = kGroundPhotoSide;
        m_Grain.header.height = kGroundPhotoSide;
        m_Grain.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
        m_Grain.header.bytes = static_cast<uint32_t>(grain.Count());
        m_Grain.pixels = std::move(grain);
    }
    MakeTextures();
}

void TerrainAsset::AdoptHoles(Deki::Buffer<uint8_t>&& coverage, int32_t side)
{
    m_Holes = Image{};
    if (side > 0 && coverage.Count() == static_cast<size_t>(side) * side)
    {
        m_Holes.header.width = side;
        m_Holes.header.height = side;
        m_Holes.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::ALPHA8);
        m_Holes.header.bytes = static_cast<uint32_t>(coverage.Count());
        m_Holes.pixels = std::move(coverage);
    }
    MakeTextures();
}

void TerrainAsset::AdoptLayers(Deki::Buffer<uint8_t>&& index, int32_t side, Deki::Buffer<uint8_t>&& grainArray)
{
    m_Index = Image{};
    m_GrainArray = Image{};
    const size_t array = static_cast<size_t>(kGroundPhotoSide) * kGroundPhotoSide * m_LayerCount;
    if (side > 0 && index.Count() == static_cast<size_t>(side) * side * 4 && grainArray.Count() == array)
    {
        m_Index.header.width = side;
        m_Index.header.height = side;
        m_Index.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
        m_Index.header.bytes = static_cast<uint32_t>(index.Count());
        m_Index.pixels = std::move(index);
        // Stored as one tall image, its layers one below the other.
        m_GrainArray.header.width = kGroundPhotoSide;
        m_GrainArray.header.height = kGroundPhotoSide * m_LayerCount;
        m_GrainArray.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::ALPHA8);
        m_GrainArray.header.bytes = static_cast<uint32_t>(grainArray.Count());
        m_GrainArray.pixels = std::move(grainArray);
    }
    MakeTextures();
}

bool TerrainAsset::Encode(Deki::Buffer<uint8_t>& out, ImageEncoder encode, void* user) const
{
    if (!Valid())
    {
        return false;
    }
    // The images in the target's format.
    Image map;
    Image grain;
    Image holes;
    Image index;
    Image grainArray;
    const auto convert = [&](const Image& from, Image& to)
    {
        to.header = from.header;
        if (from.pixels.Count() == 0)
        {
            return true;
        }
        uint8_t format = from.header.format;
        uint8_t levels = from.header.levels;
        if (encode && from.header.format == static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888) &&
            encode(from.pixels.Data(), from.header.width, from.header.height, to.pixels, format, levels, user))
        {
            to.header.format = format;
            to.header.levels = levels;
            to.header.bytes = static_cast<uint32_t>(to.pixels.Count());
            return true;
        }
        if (!to.pixels.Allocate(from.pixels.Count(), Deki::Memory::External))
        {
            return false;
        }
        std::memcpy(to.pixels.Data(), from.pixels.Data(), from.pixels.Count());
        return true;
    };
    // The index and the array as they are: numbers, and an array the GPU
    // reads uncompressed.
    if (!convert(m_Map, map) || !convert(m_Grain, grain) || !convert(m_Holes, holes) || !CopyImage(m_Index, index) ||
        !CopyImage(m_GrainArray, grainArray))
    {
        return false;
    }

    TerrainAssetHeader header;
    header.resolution = m_Mesh.resolution;
    header.size = m_Heights.size;
    header.height = m_Height;
    header.layerCount = m_LayerCount;
    header.chunksAcross = m_Mesh.chunksAcross;
    header.chunkCells = m_Mesh.chunkCells;
    header.levels = m_Mesh.levels;
    header.boundsMin[0] = m_Mesh.boundsMin.x;
    header.boundsMin[1] = m_Mesh.boundsMin.y;
    header.boundsMin[2] = m_Mesh.boundsMin.z;
    header.boundsMax[0] = m_Mesh.boundsMax.x;
    header.boundsMax[1] = m_Mesh.boundsMax.y;
    header.boundsMax[2] = m_Mesh.boundsMax.z;
    header.vertexCount = m_Mesh.VertexCount();
    header.indexCount = m_Mesh.IndexCount();
    header.chunkCount = m_Mesh.ChunkCount();
    header.map = map.header;
    header.grain = grain.header;
    header.holes = holes.header;
    header.index = index.header;
    header.grainArray = grainArray.header;

    // The heights as samples.
    const size_t corners = static_cast<size_t>(m_Heights.resolution) * m_Heights.resolution;
    Deki::Buffer<uint16_t> samples;
    if (!samples.Allocate(corners, Deki::Memory::External))
    {
        return false;
    }
    const float scale = m_Height > 0.0f ? 65535.0f / m_Height : 0.0f;
    for (size_t i = 0; i < corners; ++i)
    {
        samples[i] = static_cast<uint16_t>(std::clamp(std::lround(m_Heights.heights[i] * scale), 0L, 65535L));
    }

    Writer writer(out);
    writer.Count(sizeof(header));
    writer.Count(m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTC));
    writer.Count(m_Mesh.indices.Count() * sizeof(uint32_t));
    writer.Count(m_Mesh.chunks.Count() * sizeof(TerrainChunk));
    writer.Count(m_Mesh.surface.Count());
    writer.Count(corners * sizeof(uint16_t));
    writer.Count(map.pixels.Count());
    writer.Count(grain.pixels.Count());
    writer.Count(holes.pixels.Count());
    writer.Count(index.pixels.Count());
    writer.Count(grainArray.pixels.Count());
    if (!writer.Start())
    {
        return false;
    }
    writer.Write(&header, sizeof(header));
    writer.Write(m_Mesh.vertices.Data(), m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTC));
    writer.Write(m_Mesh.indices.Data(), m_Mesh.indices.Count() * sizeof(uint32_t));
    writer.Write(m_Mesh.chunks.Data(), m_Mesh.chunks.Count() * sizeof(TerrainChunk));
    writer.Write(m_Mesh.surface.Data(), m_Mesh.surface.Count());
    writer.Write(samples.Data(), corners * sizeof(uint16_t));
    writer.Write(map.pixels.Data(), map.pixels.Count());
    writer.Write(grain.pixels.Data(), grain.pixels.Count());
    writer.Write(holes.pixels.Data(), holes.pixels.Count());
    writer.Write(index.pixels.Data(), index.pixels.Count());
    writer.Write(grainArray.pixels.Data(), grainArray.pixels.Count());
    return true;
}

bool TerrainAsset::LoadFromMemory(const uint8_t* data, size_t size)
{
    Clear();
    if (!data)
    {
        return Fail("no data");
    }
    Reader reader(data, size);
    TerrainAssetHeader header;
    if (!reader.Read(&header, sizeof(header)) || std::memcmp(header.magic, "DTRB", 4) != 0)
    {
        return Fail("not a baked terrain");
    }
    if (header.version != kTerrainAssetVersion)
    {
        return Fail("a baked terrain of a version this build does not read; build it again");
    }
    const int32_t n = header.resolution;
    if (n < 2 || n > kMaxResolution || header.layerCount < 1 || header.layerCount > kMaxTerrainLayers)
    {
        return Fail("a baked terrain with sizes out of range");
    }
    const size_t corners = static_cast<size_t>(n) * n;
    const auto memory = Deki::Memory::External;
    Deki::Buffer<uint16_t> samples;
    if (!m_Mesh.vertices.Allocate(header.vertexCount, memory) || !m_Mesh.indices.Allocate(header.indexCount, memory) ||
        !m_Mesh.chunks.Allocate(header.chunkCount, memory) || !m_Mesh.surface.Allocate(corners * 4, memory) ||
        !samples.Allocate(corners, memory) || !m_Heights.heights.Allocate(corners, memory))
    {
        return Fail("no room for a baked terrain");
    }
    bool ok = reader.Read(m_Mesh.vertices.Data(), m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTC)) &&
              reader.Read(m_Mesh.indices.Data(), m_Mesh.indices.Count() * sizeof(uint32_t)) &&
              reader.Read(m_Mesh.chunks.Data(), m_Mesh.chunks.Count() * sizeof(TerrainChunk)) &&
              reader.Read(m_Mesh.surface.Data(), m_Mesh.surface.Count()) &&
              reader.Read(samples.Data(), corners * sizeof(uint16_t));
    const auto image = [&](const TerrainImageHeader& h, Image& out)
    {
        out.header = h;
        if (h.bytes == 0)
        {
            return true;
        }
        return out.pixels.Allocate(h.bytes, memory) && reader.Read(out.pixels.Data(), h.bytes);
    };
    ok = ok && image(header.map, m_Map) && image(header.grain, m_Grain) && image(header.holes, m_Holes) &&
         image(header.index, m_Index) && image(header.grainArray, m_GrainArray);
    if (!ok)
    {
        return Fail("the file ends before the terrain does");
    }
    for (uint32_t i = 0; i < header.indexCount; ++i)
    {
        if (m_Mesh.indices[i] >= header.vertexCount)
        {
            return Fail("a baked terrain with a corner past its last");
        }
    }

    m_Mesh.resolution = n;
    m_Mesh.chunksAcross = header.chunksAcross;
    m_Mesh.chunkCells = header.chunkCells;
    m_Mesh.levels = header.levels;
    m_Mesh.boundsMin = Deki::Vector3(header.boundsMin[0], header.boundsMin[1], header.boundsMin[2]);
    m_Mesh.boundsMax = Deki::Vector3(header.boundsMax[0], header.boundsMax[1], header.boundsMax[2]);
    m_Heights.resolution = n;
    m_Heights.size = header.size;
    const float scale = header.height / 65535.0f;
    for (size_t i = 0; i < corners; ++i)
    {
        m_Heights.heights[i] = static_cast<float>(samples[i]) * scale;
    }
    m_Height = header.height;
    m_LayerCount = header.layerCount;
    MakeTextures();
    return true;
}

bool TerrainAsset::LoadFromFile(const char* path)
{
    Clear();
    Deki::IFileSystem* files = Deki::FileSystem::GetFileSystemForPath(path);
    Deki::IFileSystem::FileHandle file =
        files ? files->OpenFile(path, Deki::IFileSystem::OpenMode::ReadBinary) : nullptr;
    if (!file)
    {
        DEKI_LOG_WARNING("TerrainAsset: cannot open %s", path ? path : "(null)");
        return false;
    }
    Deki::Buffer<uint8_t> bytes;
    const long length = files->GetFileSize(file);
    const size_t size = length > 0 ? static_cast<size_t>(length) : 0;
    bool loaded =
        size > 0 && bytes.Allocate(size, Deki::Memory::External) && files->ReadFile(file, bytes.Data(), size) == size;
    files->CloseFile(file);
    return loaded ? LoadFromMemory(bytes.Data(), size) : Fail("cannot read the file");
}

}  // namespace DekiTerrain
