#pragma once
// DrawPrimitiveUP needs vertex streams 0 and 1 at frequency 1. The game draws its objects with hardware instancing, and an Apex
// pass can run while that is still set (at a copy, at the scene's end, before one of the game's own draws). One of these beside a
// pass's saved state sets both streams for its quads and puts the game's frequencies back when it goes.
#include <d3d9.h>

class PlainStreams {
public:
    explicit PlainStreams(IDirect3DDevice9* dev) : dev_(dev) {
        for (UINT i = 0; i < 2; i++) {
            if (FAILED(dev->GetStreamSourceFreq(i, &freq_[i]))) freq_[i] = 1;
            if (freq_[i] != 1) dev->SetStreamSourceFreq(i, 1);
        }
    }
    ~PlainStreams() {
        for (UINT i = 0; i < 2; i++)
            if (freq_[i] != 1) dev_->SetStreamSourceFreq(i, freq_[i]);
    }
    PlainStreams(const PlainStreams&) = delete;
    PlainStreams& operator=(const PlainStreams&) = delete;

private:
    IDirect3DDevice9* dev_;
    UINT freq_[2] = {1, 1};
};
