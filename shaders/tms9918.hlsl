// TMS9918::recordPixel guarda os latches por dot e os padrões de sprites por linha.
ByteAddressBuffer raster : register(t0, space0);
RWTexture2D<float4> image : register(u0, space1);

static const uint palette[16] = {
    0xff000000, 0xff000000, 0xff42c821, 0xff78dc5e,
    0xffed5554, 0xfffc767d, 0xff4d52d4, 0xfff5eb42,
    0xff5455fc, 0xff7879ff, 0xff54c1d4, 0xff80cee6,
    0xff3bb021, 0xffba5bc9, 0xffcccccc, 0xffffffff
};

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint index = id.y * 256 + id.x;
    uint cell = raster.Load(4 * (index));
    // SMS: duas cores de 6 bits capturadas antes da próxima escrita na CRAM.
    if (cell & 0x80000000u)
    {
        bool sprite = (cell & 0x3000u) == 0x1000u; // Presente e sem prioridade do fundo.
        uint rgb = sprite ? cell >> 6 : cell;
        image[id.xy] = float4(rgb & 3, (rgb >> 2) & 3, (rgb >> 4) & 3, 3) / 3.0;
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
