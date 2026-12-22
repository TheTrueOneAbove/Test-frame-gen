/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdint>
#include <vector>

namespace lsfgvk::backend {

    /// Let the GPU run a translated (DXBC) shader in half precision where that is safe.
    ///
    /// The translated shaders declare every operation as exact 32-bit maths. Most of it filters
    /// 8-bit colours and features, or 16-bit flow, and gains nothing from that. This marks such
    /// operations RelaxedPrecision, and drops NoContraction everywhere. Kept at 32 bits: whatever
    /// a texture coordinate is computed from, whatever is computed from a pixel position or an
    /// image size, and the operands of divisions, logarithms and exponentials.
    ///
    /// Modules with loops, switches or phis are returned with only NoContraction removed.
    std::vector<uint32_t> relaxPrecision(const std::vector<uint32_t>& module);

}
