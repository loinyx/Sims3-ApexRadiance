// the vertex shaders the game draws its roads and pavements with, and where each keeps the road's place
#pragma once
static const struct {
    uint32_t h;
    int w;
} g_roadVS[] = {{0x01491ba1, 4}, {0x0324b027, 8}, {0x04846ba1, 8}, {0x083d2ed0, 8}, {0x0af5b7ed, 8}, {0x0fe27da7, 4}, {0x10dbe336, 8}, {0x2c4b8e9d, 8},
                {0x2f52a62e, 8}, {0x3c03b05b, 4}, {0x3dcbf7a9, 4}, {0x3e9080fe, 4}, {0x451a670d, 8}, {0x45e548fe, 4}, {0x472493d6, 4}, {0x49268a73, 4},
                {0x4c0b2410, 8}, {0x513008ed, 8}, {0x51339d44, 4}, {0x52a5409a, 8}, {0x5754f916, 8}, {0x591664c7, 4}, {0x5a17a251, 4}, {0x6145d0ec, 8},
                {0x61b21cc7, 4}, {0x6703fe0e, 8}, {0x6b89c0a6, 8}, {0x6ba63087, 4}, {0x6ce957a0, 4}, {0x7c3ed606, 4}, {0x8030d544, 4}, {0x819ba901, 8},
                {0x8929c97a, 4}, {0x89e655cd, 4}, {0x8df6937e, 8}, {0x8eeade6e, 8}, {0x92c86302, 8}, {0x96d9c021, 4}, {0x98a6cd9d, 8}, {0x98b012a3, 8},
                {0xa264dc85, 8}, {0xa955d652, 4}, {0xa9af54cf, 4}, {0xaf303f41, 4}, {0xb15e4160, 8}, {0xb17498b6, 8}, {0xb670288d, 8}, {0xb83a889a, 8},
                {0xbae816b2, 4}, {0xbaf4681e, 4}, {0xbb8a9d01, 4}, {0xbfaa960d, 8}, {0xc4fb9668, 8}, {0xc6d88dcd, 4}, {0xc7deb536, 4}, {0xc8adedcd, 4},
                {0xca7c0960, 8}, {0xcf845f6e, 8}, {0xd39069f4, 8}, {0xd4948e06, 4}, {0xd4ab649e, 4}, {0xdd9f1c81, 4}, {0xdf4b78f4, 4}, {0xdf80516e, 8},
                {0xe00363a1, 4}, {0xe07aafcd, 4}, {0xe29177cd, 4}, {0xeb07d4fb, 8}, {0xee6529b6, 8}, {0xf0456887, 4}, {0xf640f8a6, 8}, {0xfc4973f2, 8}};
