#pragma once
#include <cmath>

namespace bounce {
struct Scale { float horizontal, vertical; };
inline Scale AtPhase(double phase, double amplitude) {
    const double wave = -std::cos(6.2831853071795864769 * (phase - std::floor(phase)));
    return {float(1.0 + amplitude * wave), float(1.0 - amplitude * wave)};
}
inline Scale At(double seconds, double bpm, double amplitude) {
    return AtPhase(seconds * bpm / 60.0, amplitude);
}
// LP2's shader palette is a transposed affine matrix: three rows of four floats.
// Deform in world axes around the unit's origin. Y is up in LP2.
inline void Deform(float* rows, unsigned count, const float pivot[3], Scale scale) {
    const float factors[3] = {scale.horizontal, scale.vertical, scale.horizontal};
    for (unsigned bone = 0; bone < count; ++bone) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            float* row = rows + bone * 12 + axis * 4;
            for (unsigned col = 0; col < 3; ++col) row[col] *= factors[axis];
            row[3] = pivot[axis] + (row[3] - pivot[axis]) * factors[axis];
        }
    }
}
// Primitive 5 submits a full matrix with translation in elements 12..14.
// Native submission transposes it before uploading the first three rows.
inline void DeformWorld(float* world, const float pivot[3], Scale scale) {
    float rows[12];
    for (unsigned axis=0;axis<3;++axis)
        for (unsigned col=0;col<4;++col) rows[axis*4+col]=world[col*4+axis];
    Deform(rows,1,pivot,scale);
    for (unsigned axis=0;axis<3;++axis)
        for (unsigned col=0;col<4;++col) world[col*4+axis]=rows[axis*4+col];
}
}
