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

static_assert(std::is_trivially_copyable_v<Deki3D::VertexPNTCD>, "vertices are stored as they are in memory");
static_assert(std::is_trivially_copyable_v<TerrainCorner> && sizeof(TerrainCorner) == 4 + kMaxTerrainLayers,
              "corners are stored as they are in memory");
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
    m_Corners = Deki::Buffer<TerrainCorner>{};
    m_Shape = Image{};
    m_Holes = Image{};
    m_Layers = Image{};
    m_Horizons = Image{};
    m_Masks = Deki::Buffer<uint8_t>{};
    m_MaskCount = 0;
    m_MaskSide = 0;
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
    make(m_Shape, m_ShapeTexture);
    make(m_Holes, m_HolesTexture);
    make(m_Horizons, m_HorizonsTexture);
    // Its edge read between texels, without mipmaps: the alpha test cuts
    // where it crosses half way.
    if (m_HolesTexture.Valid())
    {
        m_HolesTexture.filter = Deki::TextureFilter::Bilinear;
    }
    // The layer textures: images `width` a side, one below the other.
    make(m_Layers, m_LayersTexture);
    if (m_LayersTexture.Valid())
    {
        const int32_t side = m_Layers.header.width;
        m_LayersTexture.layers = static_cast<uint16_t>(m_Layers.header.height / side);
        m_LayersTexture.height = static_cast<uint16_t>(side);
        m_LayersTexture.heightShift = ShiftOf(side);
    }
    m_Revision = Deki3D::NextRevision();
}

void TerrainAsset::Adopt(TerrainMesh&& mesh, TerrainHeights&& heights, float height, int32_t layerCount,
                         Deki::Buffer<TerrainCorner>&& corners, Deki::Buffer<uint8_t>&& shape)
{
    m_Mesh = std::move(mesh);
    m_Heights = std::move(heights);
    m_Height = height;
    m_LayerCount = std::clamp(layerCount, 1, kMaxTerrainLayers);
    // A terrain baked again starts without what the last one added.
    m_Holes = Image{};
    m_Layers = Image{};
    m_Horizons = Image{};
    m_Masks = Deki::Buffer<uint8_t>{};
    m_MaskCount = 0;
    m_MaskSide = 0;

    m_Corners = Deki::Buffer<TerrainCorner>{};
    if (corners.Count() == static_cast<size_t>(m_Heights.resolution) * m_Heights.resolution)
    {
        m_Corners = std::move(corners);
    }
    m_Shape = Image{};
    if (shape.Count() == static_cast<size_t>(kShapeMapSide) * kShapeMapSide * 4)
    {
        m_Shape.header.width = kShapeMapSide;
        m_Shape.header.height = kShapeMapSide;
        m_Shape.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
        m_Shape.header.bytes = static_cast<uint32_t>(shape.Count());
        m_Shape.pixels = std::move(shape);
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

void TerrainAsset::AdoptHorizons(Deki::Buffer<uint8_t>&& horizons)
{
    m_Horizons = Image{};
    if (horizons.Count() == static_cast<size_t>(kHorizonMapSide) * kHorizonMapSide * 4)
    {
        m_Horizons.header.width = kHorizonMapSide;
        m_Horizons.header.height = kHorizonMapSide;
        m_Horizons.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
        m_Horizons.header.bytes = static_cast<uint32_t>(horizons.Count());
        m_Horizons.pixels = std::move(horizons);
    }
    MakeTextures();
}

void TerrainAsset::AdoptLayerTextures(Deki::Buffer<uint8_t>&& pixels, int32_t count)
{
    m_Layers = Image{};
    constexpr size_t kImage = static_cast<size_t>(kLayerTextureSide) * kLayerTextureSide * 4;
    if (count >= 1 && count <= kMaxTerrainLayers && pixels.Count() == kImage * static_cast<size_t>(count))
    {
        m_Layers.header.width = kLayerTextureSide;
        m_Layers.header.height = kLayerTextureSide * count;
        m_Layers.header.format = static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888);
        m_Layers.header.bytes = static_cast<uint32_t>(pixels.Count());
        m_Layers.pixels = std::move(pixels);
    }
    MakeTextures();
}

void TerrainAsset::AdoptMasks(const char* const* names, int32_t count, Deki::Buffer<uint8_t>&& values, int32_t side)
{
    m_Masks = Deki::Buffer<uint8_t>{};
    m_MaskCount = 0;
    m_MaskSide = 0;
    if (names && count > 0 && count <= kMaxTerrainMasks && side >= 2 &&
        values.Count() == static_cast<size_t>(side) * side * count)
    {
        for (int32_t i = 0; i < count; ++i)
        {
            std::memset(m_MaskNames[i], 0, kMaskNameChars);
            std::strncpy(m_MaskNames[i], names[i] ? names[i] : "", kMaskNameChars - 1);
        }
        m_Masks = std::move(values);
        m_MaskCount = count;
        m_MaskSide = side;
    }
    m_Revision = Deki3D::NextRevision();
}

bool TerrainAsset::CornersAt(float x, float z, const TerrainCorner* around[4], float& fx, float& fz) const
{
    const int32_t n = m_Heights.resolution;
    if (n < 2 || m_Heights.size <= 0.0f || m_Corners.Count() != static_cast<size_t>(n) * n)
    {
        return false;
    }
    const float last = static_cast<float>(n - 1);
    const float gx = std::clamp((x / m_Heights.size + 0.5f) * last, 0.0f, last);
    const float gz = std::clamp((z / m_Heights.size + 0.5f) * last, 0.0f, last);
    const int32_t x0 = std::min(static_cast<int32_t>(gx), n - 2);
    const int32_t z0 = std::min(static_cast<int32_t>(gz), n - 2);
    fx = gx - static_cast<float>(x0);
    fz = gz - static_cast<float>(z0);
    const TerrainCorner* at = m_Corners.Data() + static_cast<size_t>(z0) * n + x0;
    around[0] = at;
    around[1] = at + 1;
    around[2] = at + n;
    around[3] = at + n + 1;
    return true;
}

Deki::Vector3 TerrainAsset::NormalAt(float x, float z) const
{
    if (m_Heights.resolution < 2)
    {
        return Deki::Vector3(0.0f, 1.0f, 0.0f);
    }
    const float step = m_Heights.size / static_cast<float>(m_Heights.resolution - 1);
    const float dx = m_Heights.Sample(x + step, z) - m_Heights.Sample(x - step, z);
    const float dz = m_Heights.Sample(x, z + step) - m_Heights.Sample(x, z - step);
    Deki::Vector3 normal(-dx, 2.0f * step, -dz);
    normal.Normalize();
    return normal;
}

bool TerrainAsset::ColourAt(float x, float z, float rgb[3]) const
{
    rgb[0] = rgb[1] = rgb[2] = 0.5f;
    const TerrainCorner* around[4];
    float fx = 0.0f, fz = 0.0f;
    if (!CornersAt(x, z, around, fx, fz))
    {
        return false;
    }
    for (int ch = 0; ch < 3; ++ch)
    {
        const auto at = [&](int corner) { return static_cast<float>((around[corner]->colour >> (ch * 8)) & 0xFFu); };
        const float top = at(0) + (at(1) - at(0)) * fx;
        const float bottom = at(2) + (at(3) - at(2)) * fx;
        rgb[ch] = (top + (bottom - top) * fz) / 255.0f;
    }
    return true;
}

void TerrainAsset::LayersAt(float x, float z, float* shares, int32_t count) const
{
    if (!shares || count <= 0)
    {
        return;
    }
    for (int32_t i = 0; i < count; ++i)
    {
        shares[i] = 0.0f;
    }
    shares[0] = 1.0f;
    const TerrainCorner* around[4];
    float fx = 0.0f, fz = 0.0f;
    if (!CornersAt(x, z, around, fx, fz))
    {
        return;
    }
    shares[0] = 0.0f;
    for (int32_t layer = 0; layer < m_LayerCount; ++layer)
    {
        const auto at = [&](int corner) { return static_cast<float>(around[corner]->layers[layer]); };
        const float top = at(0) + (at(1) - at(0)) * fx;
        const float bottom = at(2) + (at(3) - at(2)) * fx;
        // One the caller does not count is counted as the first.
        shares[layer < count ? layer : 0] += (top + (bottom - top) * fz) / 255.0f;
    }
}

const char* TerrainAsset::MaskName(int32_t mask) const
{
    return mask >= 0 && mask < m_MaskCount ? m_MaskNames[mask] : "";
}

int32_t TerrainAsset::FindMask(const char* name) const
{
    for (int32_t i = 0; name && i < m_MaskCount; ++i)
    {
        if (std::strncmp(m_MaskNames[i], name, kMaskNameChars) == 0)
        {
            return i;
        }
    }
    return -1;
}

float TerrainAsset::MaskAt(int32_t mask, float x, float z) const
{
    if (mask < 0 || mask >= m_MaskCount || m_MaskSide < 2 || m_Heights.size <= 0.0f)
    {
        return 0.0f;
    }
    const float last = static_cast<float>(m_MaskSide - 1);
    const float gx = std::clamp((x / m_Heights.size + 0.5f) * last, 0.0f, last);
    const float gz = std::clamp((z / m_Heights.size + 0.5f) * last, 0.0f, last);
    const int32_t x0 = std::min(static_cast<int32_t>(gx), m_MaskSide - 2);
    const int32_t z0 = std::min(static_cast<int32_t>(gz), m_MaskSide - 2);
    const float fx = gx - static_cast<float>(x0);
    const float fz = gz - static_cast<float>(z0);
    const uint8_t* values = m_Masks.Data() + static_cast<size_t>(mask) * m_MaskSide * m_MaskSide;
    const auto at = [&](int32_t tx, int32_t tz)
    { return static_cast<float>(values[static_cast<size_t>(tz) * m_MaskSide + tx]); };
    const float top = at(x0, z0) + (at(x0 + 1, z0) - at(x0, z0)) * fx;
    const float bottom = at(x0, z0 + 1) + (at(x0 + 1, z0 + 1) - at(x0, z0 + 1)) * fx;
    return (top + (bottom - top) * fz) / 255.0f;
}

bool TerrainAsset::Encode(Deki::Buffer<uint8_t>& out, ImageEncoder encode, void* user) const
{
    if (!Valid())
    {
        return false;
    }
    // The images in the target's format.
    Image shape;
    Image holes;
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
    if (!convert(m_Shape, shape) || !convert(m_Holes, holes))
    {
        return false;
    }
    // The layer textures as they are: a GPU reads an array uncompressed.
    const Image& layers = m_Layers;
    // The horizons as they are: compressed, their steps would show as
    // bands of shadow.
    const Image& horizons = m_Horizons;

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
    header.shape = shape.header;
    header.holes = holes.header;
    header.layers = layers.header;
    header.horizons = horizons.header;
    header.maskCount = m_MaskCount;
    header.maskSide = m_MaskSide;
    const size_t maskNames = static_cast<size_t>(m_MaskCount) * kMaskNameChars;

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
    // A terrain baked without its corners' paint stores them all of the
    // first layer.
    Deki::Buffer<TerrainCorner> paint;
    const TerrainCorner* painted = m_Corners.Data();
    if (m_Corners.Count() != corners)
    {
        if (!paint.Allocate(corners, Deki::Memory::External))
        {
            return false;
        }
        for (size_t i = 0; i < corners; ++i)
        {
            paint[i] = TerrainCorner{};
            paint[i].layers[0] = 255;
        }
        painted = paint.Data();
    }
    writer.Count(m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTCD));
    writer.Count(m_Mesh.indices.Count() * sizeof(uint32_t));
    writer.Count(m_Mesh.chunks.Count() * sizeof(TerrainChunk));
    writer.Count(m_Mesh.surface.Count());
    writer.Count(corners * sizeof(uint16_t));
    writer.Count(corners * sizeof(TerrainCorner));
    writer.Count(shape.pixels.Count());
    writer.Count(holes.pixels.Count());
    writer.Count(layers.pixels.Count());
    writer.Count(horizons.pixels.Count());
    if (m_MaskCount > 0)
    {
        writer.Count(maskNames);
        writer.Count(m_Masks.Count());
    }
    if (!writer.Start())
    {
        return false;
    }
    writer.Write(&header, sizeof(header));
    writer.Write(m_Mesh.vertices.Data(), m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTCD));
    writer.Write(m_Mesh.indices.Data(), m_Mesh.indices.Count() * sizeof(uint32_t));
    writer.Write(m_Mesh.chunks.Data(), m_Mesh.chunks.Count() * sizeof(TerrainChunk));
    writer.Write(m_Mesh.surface.Data(), m_Mesh.surface.Count());
    writer.Write(samples.Data(), corners * sizeof(uint16_t));
    writer.Write(painted, corners * sizeof(TerrainCorner));
    writer.Write(shape.pixels.Data(), shape.pixels.Count());
    writer.Write(holes.pixels.Data(), holes.pixels.Count());
    writer.Write(layers.pixels.Data(), layers.pixels.Count());
    writer.Write(horizons.pixels.Data(), horizons.pixels.Count());
    if (m_MaskCount > 0)
    {
        writer.Write(m_MaskNames, maskNames);
        writer.Write(m_Masks.Data(), m_Masks.Count());
    }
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
        !samples.Allocate(corners, memory) || !m_Heights.heights.Allocate(corners, memory) ||
        !m_Corners.Allocate(corners, memory))
    {
        return Fail("no room for a baked terrain");
    }
    bool ok = reader.Read(m_Mesh.vertices.Data(), m_Mesh.vertices.Count() * sizeof(Deki3D::VertexPNTCD)) &&
              reader.Read(m_Mesh.indices.Data(), m_Mesh.indices.Count() * sizeof(uint32_t)) &&
              reader.Read(m_Mesh.chunks.Data(), m_Mesh.chunks.Count() * sizeof(TerrainChunk)) &&
              reader.Read(m_Mesh.surface.Data(), m_Mesh.surface.Count()) &&
              reader.Read(samples.Data(), corners * sizeof(uint16_t)) &&
              reader.Read(m_Corners.Data(), corners * sizeof(TerrainCorner));
    const auto image = [&](const TerrainImageHeader& h, Image& out)
    {
        out.header = h;
        if (h.bytes == 0)
        {
            return true;
        }
        return out.pixels.Allocate(h.bytes, memory) && reader.Read(out.pixels.Data(), h.bytes);
    };
    // The layer textures, when there are any, are square images of an
    // array, a layer each.
    const TerrainImageHeader& layers = header.layers;
    if (layers.bytes != 0 &&
        (layers.width <= 0 || layers.width > 4096 || layers.height != layers.width * header.layerCount ||
         layers.format != static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888) ||
         layers.bytes != static_cast<uint32_t>(layers.width) * layers.height * 4u))
    {
        return Fail("a baked terrain with layer textures out of range");
    }
    const TerrainImageHeader& horizons = header.horizons;
    if (horizons.bytes != 0 &&
        (horizons.width != kHorizonMapSide || horizons.height != kHorizonMapSide ||
         horizons.format != static_cast<uint8_t>(Deki3D::TexelFormat::RGBA8888) ||
         horizons.bytes != static_cast<uint32_t>(kHorizonMapSide) * kHorizonMapSide * 4u))
    {
        return Fail("a baked terrain with a horizon map out of range");
    }
    ok = ok && image(header.shape, m_Shape) && image(header.holes, m_Holes) && image(layers, m_Layers) &&
         image(horizons, m_Horizons);
    if (ok && header.maskCount > 0)
    {
        if (header.maskCount > kMaxTerrainMasks || header.maskSide < 2 || header.maskSide > 4096)
        {
            return Fail("a baked terrain with masks out of range");
        }
        const size_t texels = static_cast<size_t>(header.maskSide) * header.maskSide * header.maskCount;
        ok = reader.Read(m_MaskNames, static_cast<size_t>(header.maskCount) * kMaskNameChars) &&
             m_Masks.Allocate(texels, memory) && reader.Read(m_Masks.Data(), texels);
        for (int32_t i = 0; i < header.maskCount; ++i)
        {
            m_MaskNames[i][kMaskNameChars - 1] = 0;
        }
        m_MaskCount = header.maskCount;
        m_MaskSide = header.maskSide;
    }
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
