// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>

namespace lab {
struct TestLane {
    static constexpr double pi=3.141592653589793;
    bool placed=false;
    unsigned segment=0;
    double startYaw=0, heading=0, east=0, north=0, distance=0;

    // OpenXR forward is -Z. Positive lane headings turn toward the starting right.
    bool face(const float* q) {
        const double x=q[0], y=q[1], z=q[2], w=q[3];
        const double norm=x*x+y*y+z*z+w*w;
        const double right=-2*(x*z+w*y), forward=norm-2*(x*x+y*y);
        if (!(norm>.85 && norm<1.15 && std::hypot(right,forward)>.15*norm)) return false;
        const double yaw=std::atan2(right,forward);
        if (!placed) {
            placed=true;
            ++segment;
            startYaw=yaw;
            east=north=0;
        }
        heading=std::remainder(yaw-startYaw,2*pi);
        return true;
    }

    void advance(double forward,double dt,double right=0.) {
        if (!placed || !(dt>0 && dt<.16)) return;
        east+=(std::sin(heading)*forward+std::cos(heading)*right)*dt;
        north+=(std::cos(heading)*forward-std::sin(heading)*right)*dt;
        distance+=std::hypot(forward,right)*dt;
    }
};
}
