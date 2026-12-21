// TMS9918::recordPixel guarda os latches por dot e os padrões de sprites por linha.
ByteAddressBuffer raster : register(t0, space0);
RWTexture2D<float4> image : register(u0, space1);

cbuffer Display : register(b0, space2)
{
    uint outputWidth;
    uint cropLeft;
    uint oddLinePercent;
    uint effects; // bits 0 e 1: dithering e transparência. Bit 2: LCD.
};

void writePixel(uint2 pos, uint3 rgb)
{
    if (pos.y & 1)
        rgb = rgb * oddLinePercent / 100u;
    image[pos] = float4(rgb, 255) / 255.0;
}

static const uint palette[16] = {
    0xff000000, 0xff000000, 0xff42c821, 0xff78dc5e,
    0xffed5554, 0xfffc767d, 0xff4d52d4, 0xfff5eb42,
    0xff5455fc, 0xff7879ff, 0xff54c1d4, 0xff80cee6,
    0xff3bb021, 0xffba5bc9, 0xffcccccc, 0xffffffff
};

// Mode 4: a mesma organização de SegaVDP::beginLine e recordTile.
uint paletteColor(uint base, uint entry)
{
    return (raster.Load(4 * (base + 1 + entry / 2)) >> ((entry & 1) * 16)) & 4095;
}

uint mode4(uint x, uint base, uint header, bool layers)
{
    bool lcd = !layers && (header & 0x20000000u) != 0;
    bool masked = (header & 8) && x < 8;
    uint fine = header & 7;
    uint entry = 0;
    bool priority = false;
    if (x >= fine)
    {
        uint offset = x - fine;
        uint slot = x >= 192 && offset < 192 ? (lcd ? 21 : 32) : offset / 8 - (lcd ? 5 : 0);
        uint2 tile = raster.Load2(4 * (base + 17 + 2 * slot));
        uint col = (offset & 7) ^ ((tile.y & 512) ? 0 : 7);
        uint ink = (tile.x >> (col * 4)) & 15;
        entry = ((tile.y >> 7) & 16) | ink;
        priority = ink && (tile.y & 4096);
    }
    uint sprite = 0;
    if ((layers || !priority) && !masked)
    {
        [loop]
        for (uint i = 0; i < ((header >> 16) & 127); ++i)
        {
            uint2 s = raster.Load2(4 * (base + (lcd ? 61 : 83) + 2 * i));
            uint bit = (x + 32 - (s.x & 511)) >> (s.x >> 9);
            if (bit >= 8)
                continue;
            uint planes = s.y >> (7 - bit);
            uint ink = (planes & 1) | ((planes >> 7) & 2) |
                       ((planes >> 14) & 4) | ((planes >> 21) & 8);
            if (ink)
            {
                sprite = 16 + ink;
                break;
            }
        }
    }
    uint rgb = paletteColor(base, (!layers && sprite) ? sprite : entry);
    if (layers)
        rgb |= 0x4000000u | (priority ? 0x2000000u : 0u) |
               (sprite ? 0x1000000u | (paletteColor(base, sprite) << 12) : 0u);
    return masked ? ((header >> 4) & 4095) : rgb;
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= outputWidth)
        return;
    uint x = id.x + cropLeft;
    uint row = raster.Load(4 * id.y);
    if (row & 0x80000000u)
    {
        uint baseRow = row & 0x7fffffffu;
        uint header = raster.Load(4 * baseRow);
        uint rgb;
        if (header & 0x40000000u)
            rgb = mode4(x + ((header & 0x20000000u) ? 48 : 0), baseRow, header, false);
        else
        {
            uint pixel = raster.Load(4 * (baseRow + x));
            rgb = (pixel & 0x3000000u) == 0x1000000u ? pixel >> 12 : pixel;
        }
        writePixel(id.xy, uint3(rgb & 15, (rgb >> 4) & 15, (rgb >> 8) & 15) * 17u);
        return;
    }
    uint cell = raster.Load(4 * (192 + id.y * 256 + x));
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
        uint base = row;
        uint count = raster.Load(4 * (base));
        [loop]
        for (uint i = 0; i < count; ++i)
        {
            uint s = raster.Load(4 * (base + 1 + 2 * i));
            uint ink = (s >> 8) & 15;
            if (!(s & (1u << 16)) || ink == 0)
                continue;
            uint dx = x + ((s & 0x8000) ? 32u : 0u) - (s & 255);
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
    writePixel(id.xy, uint3(rgba & 255, (rgba >> 8) & 255, (rgba >> 16) & 255));
}

// Cada grupo produz uma linha completa. Os pares anterior/atual e atual/seguinte
// são examinados nessa ordem para reproduzir a sobreposição de Mode4Filters.
groupshared uint samples[3 * 256];
groupshared uint paint[3 * 256];

uint rgba8(uint code)
{
    return 0xff000000u | ((code & 15) | ((code & 240) << 4) | ((code & 3840) << 8)) * 17;
}

uint meanColor(uint a, uint b)
{
    return (a & b) + (((a ^ b) & 0xfefefefeu) >> 1);
}

uint planeColor(uint cell, uint plane)
{
    uint result = 0;
    if (cell & 0x4000000u)
    {
        if (plane == 1)
            result = (cell & 0x1000000u) ? rgba8(cell >> 12) : 0;
        else if (plane == 0 || (cell & 0x2000000u))
            result = rgba8(cell);
    }
    return result;
}

void scanPair(uint plane, uint first, uint y)
{
    uint delta = plane == 1 ? 0 : (raster.Load(4 * (y + 1)) >> 16) - (raster.Load(4 * y) >> 16);
    uint x = 0;
    [loop]
    while (x <= 252)
    {
        uint pos = first + x;
        uint a = planeColor(samples[pos], plane);
        uint second = planeColor(samples[pos + 1], plane);
        uint third = planeColor(samples[pos + 2], plane);
        uint b = a == second ? third : second;
        if (a == b || (plane && a && b))
        {
            ++x;
            continue;
        }
        uint stepSize = (a == second || second == third) ? 2 : 1;
        uint phase = (stepSize == 2 && a != second) ? 1 : 0;
        uint left = (x + delta) & 255;
        uint limit = 256 - max(x, left);
        uint count = 0;
        [loop]
        while (count < limit)
        {
            bool invert = ((count + phase) & stepSize) != 0;
            uint top = samples[pos + count];
            uint bottom = samples[first + 256 + left + count];
            if (!(top & bottom & 0x4000000u) ||
                planeColor(top, plane) != (invert ? b : a) ||
                planeColor(bottom, plane) != (invert ? a : b))
                break;
            ++count;
        }
        if (count < (stepSize == 2 ? 6 : 4))
        {
            ++x;
            continue;
        }
        uint color = plane ? (a ? a : b) : meanColor(a, b);
        uint dst = plane * 256 + (first == 0 ? left : x);
        [loop]
        for (uint j = 0; j < count; ++j)
            paint[dst + j] = color;
        x += count;
    }
}

[numthreads(256, 1, 1)]
void filtered(uint3 id : SV_DispatchThreadID)
{
    uint x = id.x;
    uint y = id.y + ((effects & 4) ? 24 : 0);
    [unroll]
    for (uint i = 0; i < 3; ++i)
    {
        uint lineY = clamp(int(y) + int(i) - 1, 0, 191);
        uint base = raster.Load(4 * lineY) & 65535;
        uint header = raster.Load(4 * base);
        uint cell;
        if (header & 0x40000000u)
            cell = mode4(x, base, header, true);
        else
            cell = raster.Load(4 * (base + x));
        samples[i * 256 + x] = cell;
        paint[i * 256 + x] = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    // Um escritor por plano preserva a ordem de busca das faixas ABAB e AABBAA.
    if (x < 3 && (effects & (x == 0 ? 1u : 2u)))
    {
        if (y > 0)
            scanPair(x, 0, y - 1);
        if (y < 191)
            scanPair(x, 256, y);
    }
    GroupMemoryBarrierWithGroupSync();
    uint left = cropLeft + ((effects & 4) ? 48 : 0);
    if (x < left || x >= left + outputWidth)
        return;
    uint cell = samples[256 + x];
    uint bg = paint[x] ? paint[x] : rgba8(cell);
    uint sprite = (cell & 0x1000000u) ? rgba8(cell >> 12) : 0;
    bool priority = (cell & 0x2000000u) != 0;
    uint rgb = sprite && !priority ? sprite : bg;
    if (!priority && paint[256 + x])
        rgb = meanColor(paint[256 + x], bg);
    if (sprite && paint[512 + x])
        rgb = meanColor(paint[512 + x], sprite);
    writePixel(uint2(x - left, id.y), uint3(rgb & 255, (rgb >> 8) & 255, (rgb >> 16) & 255));
}
