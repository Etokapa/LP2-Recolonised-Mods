#pragma once
#include <cmath>
namespace bounce {
struct RGB { float r,g,b; };
// Full-saturation HSV rainbow. No orange multiplication: native blend-color override.
inline RGB Rainbow(double cycles) {
    double h = (cycles - std::floor(cycles)) * 6;
    const int sector = int(h);
    const float f = float(h-sector), q=1-f;
    switch(sector) {
    case 0:return {1,f,0};case 1:return {q,1,0};case 2:return {0,1,f};
    case 3:return {0,q,1};case 4:return {f,0,1};default:return {1,0,q};
    }
}
}
