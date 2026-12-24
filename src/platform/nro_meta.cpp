// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/nro_meta.hpp"

#include <cstdio>
#include <cstring>
#include <switch.h>

namespace nro {

std::string readDisplayVersion(const std::string& nroPath) {
    FILE* f = fopen(nroPath.c_str(), "rb");
    if (!f) return {};

    std::string result;
    NroStart start;
    NroHeader header;
    NroAssetHeader aset;

    do {
        if (fread(&start, sizeof(start), 1, f) != 1) break;
        if (fread(&header, sizeof(header), 1, f) != 1) break;
        if (header.magic != NROHEADER_MAGIC) break;

        // The asset section immediately follows the NRO image (header.size).
        if (fseek(f, (long)header.size, SEEK_SET) != 0) break;
        if (fread(&aset, sizeof(aset), 1, f) != 1) break;
        if (aset.magic != NROASSETHEADER_MAGIC) break;
        if (aset.nacp.size < sizeof(NacpStruct)) break;

        if (fseek(f, (long)(header.size + aset.nacp.offset), SEEK_SET) != 0) break;

        // Only the fields we need: read the whole NACP on the heap (0x4000 bytes).
        NacpStruct* nacp = new NacpStruct;
        if (fread(nacp, sizeof(NacpStruct), 1, f) == 1) {
            char ver[sizeof(nacp->display_version) + 1];
            memcpy(ver, nacp->display_version, sizeof(nacp->display_version));
            ver[sizeof(nacp->display_version)] = '\0';
            result = ver;
        }
        delete nacp;
    } while (false);

    fclose(f);

    // Sanitize: printable ASCII only.
    std::string clean;
    for (char c : result)
        if (c >= 0x20 && c < 0x7f) clean += c;
    return clean;
}

} // namespace nro
