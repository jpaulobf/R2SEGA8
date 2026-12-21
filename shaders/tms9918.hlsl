// TMS9918::recordPixel guarda os latches por dot e os padrões de sprites por linha.
ByteAddressBuffer raster : register(t0, space0);
RWTexture2D<float4> image : register(u0, space1);

static const uint palette[16] = {
    0xff000000, 0xff000000, 0xff42c821, 0xff78dc5e,
    0xffed5554, 0xfffc767d, 0xff4d52d4, 0xfff5eb42,
    0xff5455fc, 0xff7879ff, 0xff54c1d4, 0xff80cee6,
    0xff3bb021, 0xffba5bc9, 0xffcccccc, 0xffffffff
};

// Mode 4: a mesma organização de SegaVDP::beginLine e recordTile.
uint mode4(uint x, uint base, uint header)
{
    bool masked = (header & 8) && x < 8;
    uint fine = header & 7;
    uint entry = 0;
    bool priority = false;
    if (x >= fine)
    {
        uint offset = x - fine;
        uint slot = x >= 192 && offset < 192 ? 32 : offset / 8;
        uint2 tile = raster.Load2(4 * (base + 17 + 2 * slot));
        uint col = (offset & 7) ^ ((tile.y & 512) ? 0 : 7);
        uint ink = (tile.x >> (col * 4)) & 15;
        entry = ((tile.y >> 7) & 16) | ink;
        priority = ink && (tile.y & 4096);
    }
    if (!priority && !masked)
    {
        [loop]
        for (uint i = 0; i < ((header >> 16) & 127); ++i)
        {
            uint2 s = raster.Load2(4 * (base + 83 + 2 * i));
            uint bit = (x + 32 - (s.x & 511)) >> (s.x >> 9);
            if (bit >= 8)
                continue;
            uint planes = s.y >> (7 - bit);
            uint ink = (planes & 1) | ((planes >> 7) & 2) |
                       ((planes >> 14) & 4) | ((planes >> 21) & 8);
            if (ink)
            {
                entry = 16 + ink;
                break;
            }
        }
    }
    uint rgb = raster.Load(4 * (base + 1 + entry / 2)) >> ((entry & 1) * 16);
    return (masked ? header >> 4 : rgb) & 4095;
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint baseRow = id.y * 256;
    uint header = raster.Load(4 * baseRow);
    // O upload já começa na linha 24 para o LCD. O scroll continua em coordenadas do VDP.
    uint x = id.x + ((header & 0x20000000u) ? 48 : 0);
    uint cell = raster.Load(4 * (baseRow + x));
    if (header & 0x80000000u)
    {
        uint rgb;
        if (header & 0x40000000u)
            rgb = mode4(x, baseRow, header);
        else
            rgb = (cell & 0x3000000u) == 0x1000000u ? cell >> 12 : cell;
        image[id.xy] = float4(rgb & 15, (rgb >> 4) & 15, (rgb >> 8) & 15, 15) / 15.0;
        return;
    }
    uint color = (cell >> 20) & 15;
    if (cell & (1u << 24))
    {
        uint column = (cell >> 16) & 7;
        bool fg = (cell & (1u << 19)) ? column < 4 : (cell & (128u >> column)) != 0;
        uint tile = (cell >> (fg ? 12 : 8)) & 15;
        if (tile != 0)
            color = tile;
    }
    if (cell & (1u << 25))
    {
        uint base = 256 * 192 + id.y * 65;
        uint count = raster.Load(4 * (base));
        [loop]
        for (uint i = 0; i < count; ++i)
        {
            uint s = raster.Load(4 * (base + 1 + 2 * i));
            uint ink = (s >> 8) & 15;
            if (!(s & (1u << 16)) || ink == 0)
                continue;
            uint dx = id.x + ((s & 0x8000) ? 32u : 0u) - (s & 255);
            uint bit = dx >> ((s >> 18) & 1);
            if (bit >= ((s & (1u << 17)) ? 16u : 8u))
                continue;
            if (raster.Load(4 * (base + 2 + 2 * i)) & (0x8000u >> bit))
            {
                color = ink;
                break;
            }
        }
    }
    uint rgba = palette[color];
    image[id.xy] = float4(rgba & 255, (rgba >> 8) & 255, (rgba >> 16) & 255, 255) / 255.0;
}
