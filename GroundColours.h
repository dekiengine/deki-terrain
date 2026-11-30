#pragma once

#include "TerrainTextures.h"

#include "deki-3d/Mesh3D.h"
#include "deki-rendering/Etc2.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace DekiTerrain
{

// A ground map's colours, a texel at a time, however it is stored: on its
// left half the ground's colour times its shade (TerrainTextures.h's
// BuildGroundMap). An exported one is in ETC2 blocks; the last one decoded
// is kept, as texels are asked for side by side.
class GroundColours
{
public:
    explicit GroundColours(const Deki3D::Texture3D& map)
        : m_Map(map)
    {
        if (!map.Valid() || map.palette)
        {
            return;
        }
        m_Plain = map.format == Deki3D::TexelFormat::RGBA8888;
        m_Blocks = Deki3D::IsCompressed(map.format);
    }

    bool Known() const { return m_Plain || m_Blocks; }
    // The left half's side, in texels.
    int Side() const { return m_Map.height; }

    // Texel (x, y)'s colour, as the ground shows it: over the map's range of shade.
    void At(int x, int y, uint8_t rgb[3])
    {
        const uint8_t* texel;
        if (m_Plain)
        {
            texel = m_Map.pixels + (static_cast<size_t>(y) * m_Map.width + x) * 4;
        }
        else
        {
            const bool alpha = m_Map.format == Deki3D::TexelFormat::ETC2_RGBA8;
            const size_t block = static_cast<size_t>(y / 4) * ((m_Map.width + 3) / 4) + x / 4;
            if (block != m_Block)
            {
                DekiRendering::DecodeEtc2Block(alpha ? DekiRendering::Etc2Format::RGBA8
                                                     : DekiRendering::Etc2Format::RGB8,
                                               m_Map.pixels + block * (alpha ? 16 : 8), m_Texels);
                m_Block = block;
            }
            texel = m_Texels + ((y & 3) * 4 + (x & 3)) * 4;
        }
        for (int i = 0; i < 3; ++i)
        {
            rgb[i] = static_cast<uint8_t>(std::min(texel[i] * kGroundShadeRange + 0.5f, 255.0f));
        }
    }

private:
    const Deki3D::Texture3D& m_Map;
    bool m_Plain = false;
    bool m_Blocks = false;
    size_t m_Block = static_cast<size_t>(-1);
    uint8_t m_Texels[64] = {};
};

}  // namespace DekiTerrain
