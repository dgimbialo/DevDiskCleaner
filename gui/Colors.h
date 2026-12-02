// Row colors per risk level, shared by the main list and the cleaning confirmation.
#pragma once

#include <windows.h>

#include <ddc/Model.h>

inline COLORREF RiskColor(ddc::Risk r) {
    switch (r) {
    case ddc::Risk::Safe: return RGB(222, 244, 222);
    case ddc::Risk::PackageCache: return RGB(255, 247, 207);
    case ddc::Risk::Unused: return RGB(255, 228, 200);
    case ddc::Risk::Used: return RGB(255, 214, 214);
    case ddc::Risk::Forbidden: return RGB(228, 228, 228);
    }
    return RGB(255, 255, 255);
}
