// Extracts CA from an ACTUAL_PLAYER subobject if valid
bool TryReadActualPlayerCA(uintptr_t actualPlayer, int16_t* outCA, int16_t* outPA = nullptr, int16_t* outHeight = nullptr) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(actualPlayer), 0x22)) {
        return false;
    }
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
    if (vtable < 0x00400000 || vtable > 0x01800000) {
        return false;
    }

    int16_t ca     = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
    int16_t pa     = *reinterpret_cast<int16_t*>(actualPlayer + 0x16);
    int16_t height = *reinterpret_cast<int16_t*>(actualPlayer + 0x1E);

    // Allow negative PA (-10..-1) as well as 1..200
    if (ca <= 0 || ca > 200 || pa == 0 || pa < -10 || pa > 200 || height < 120 || height > 230) {
        return false;
    }

    if (outCA)     *outCA     = ca;
    if (outPA)     *outPA     = pa;
    if (outHeight) *outHeight = height;
    return true;
}

bool TryResolvePersonArray(uintptr_t tableBase, void*** outPersons, int* outCount) {
    if (!IsReadablePtr(reinterpret_cast<void*>(tableBase), 8)) return false;

    uintptr_t personArray = *reinterpret_cast<uintptr_t*>(tableBase + 0x04);
    if (!IsReadablePtr(reinterpret_cast<void*>(personArray), 12)) return false;

    void** rawPersons = *reinterpret_cast<void***>(personArray + 0x04);
    int    personCnt  = *reinterpret_cast<int*>(personArray + 0x08);
    if (personCnt <= 0 || personCnt > 500000 ||
        !IsReadablePtr(rawPersons, static_cast<size_t>(personCnt) * sizeof(void*))) {
        return false;
    }

    *outPersons = rawPersons;
    *outCount   = personCnt;
    return true;
}

int16_t LookupCAFromDatabaseByUID(int32_t targetUid, int16_t expectedHeight, int16_t expectedPA) {
    if (targetUid <= 0 || *reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) {
        return 0;
    }

    void** rawPersons = nullptr;
    int    personCnt  = 0;

    // 1. Dereference G_DATABASE pointer first: (*(DATABASE**)0x0183FE98) + 0x0C
    uintptr_t dbPtr = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE);
    bool foundArray = false;
    if (IsReadablePtr(reinterpret_cast<void*>(dbPtr), 0x14)) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(dbPtr + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }

    // 2. Fallback if 0x0183FE98 is a static struct base rather than a pointer
    if (!foundArray) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }

    if (!foundArray) {
        return 0;
    }

    // Reset cache if a new save or database was loaded
    if (rawPersons != s_TrackedPersonArray || personCnt != s_TrackedPersonCount) {
        s_PlayerCACache.clear();
        s_TrackedPersonArray = rawPersons;
        s_TrackedPersonCount = personCnt;
    }

    auto cached = s_PlayerCACache.find(targetUid);
    if (cached != s_PlayerCACache.end()) {
        return cached->second;
    }

    for (int i = 0; i < personCnt; ++i) {
        uint8_t* person = reinterpret_cast<uint8_t*>(rawPersons[i]);
        if (!IsReadablePtr(person, 0x30)) continue;

        int32_t uid18 = *reinterpret_cast<int32_t*>(person + 0x18);
        int32_t uid08 = *reinterpret_cast<int32_t*>(person + 0x08);
        if (uid18 != targetUid && uid08 != targetUid) {
            continue;
        }

        // 1) Direct pointer fields on PERSON (+0x04..+0x98)
        for (int off = 0x04; off <= 0x98; off += 4) {
            if (!IsReadablePtr(person + off, 4)) break;
            uintptr_t candPtr = *reinterpret_cast<uintptr_t*>(person + off);
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerCA(candPtr, &ca, &pa, &height) &&
                pa == expectedPA && height == expectedHeight) {
                s_PlayerCACache[targetUid] = ca;
                return ca;
            }
        }

        // 2) Inline embedded ACTUAL_PLAYER subobject inside outer PLAYER (+0x60..+0x140)
        for (int off = 0x60; off <= 0x140; off += 4) {
            uintptr_t candInline = reinterpret_cast<uintptr_t>(person) + off;
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerCA(candInline, &ca, &pa, &height) &&
                pa == expectedPA && height == expectedHeight) {
                s_PlayerCACache[targetUid] = ca;
                return ca;
            }
        }

        break;
    }

    return 0;
}

// 2. Player Personal / Profile Screen (0x00546760)
void __fastcall Hooked_DeserializeProfile(void* panel, void* /*edx*/, int msg) {
    Original_DeserializeProfile(panel, msg);

    if (!IsReadablePtr(panel, 0x143A)) return;

    uintptr_t p = reinterpret_cast<uintptr_t>(panel);

    uint8_t isPlayer = *reinterpret_cast<uint8_t*>(p + 0x1364);
    if (isPlayer == 0) return;

    int32_t  personUid = *reinterpret_cast<int32_t*>(p + 0x1294);
    int16_t* heightPtr = reinterpret_cast<int16_t*>(p + 0x1436);
    int16_t  height    = *heightPtr;
    int16_t  pa        = *reinterpret_cast<int16_t*>(p + 0x1438);

    // Allow negative PA (-10..-1) as well as 1..200
    if (personUid > 0 && height >= 120 && height <= 230 && pa != 0 && pa >= -10 && pa <= 200) {
        int16_t ca = LookupCAFromDatabaseByUID(personUid, height, pa);
        if (ca > 0 && ca <= 200) {
            *heightPtr = ca;
        }
    }
}
