#pragma once

#include <QByteArray>

namespace Tests {

// Small valid 360x360 @ 60fps Lottie loop shared by Lottie and Highlights tests.
inline const QByteArray kLottieSample = R"json({
    "v":"5.7.4","fr":60,"ip":0,"op":60,"w":360,"h":360,"assets":[],
    "layers":[{
        "ty":4,"ind":1,"ip":0,"op":60,"st":0,
        "ks":{"p":{"a":1,"k":[
            {"t":0,"s":[90,180,0],"i":{"x":0.5,"y":0.5},"o":{"x":0.5,"y":0.5}},
            {"t":30,"s":[270,180,0],"i":{"x":0.5,"y":0.5},"o":{"x":0.5,"y":0.5}},
            {"t":60,"s":[90,180,0]}
        ]}},
        "shapes":[
            {"ty":"rc","p":{"a":0,"k":[0,0]},"s":{"a":0,"k":[60,60]},"r":{"a":0,"k":4}},
            {"ty":"fl","c":{"a":0,"k":[1,0.415686,0.270588,1]},"o":{"a":0,"k":100},"r":1}
        ]
    }]
})json";

} // namespace Tests
