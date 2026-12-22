// rmdl_report.cpp
// -rmdlreport and -stripmodel for compiled Apex Legends models.
//
// The files can come from anywhere, so nothing in here casts file data to a
// struct. Every read goes through Blob, which checks the bounds.

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <vector>

#include "rmdl_report.h"

namespace
{
const int kMaxCount = 65536; // sanity limit for any count that is read from a file

struct Blob
{
    std::vector<uint8_t> data;
    mutable bool bad = false; // set by any read outside of the file

    int64_t Size() const { return (int64_t)data.size(); }
    bool Has(int64_t offset, int64_t bytes) const
    {
        return offset >= 0 && bytes >= 0 && offset <= Size() && bytes <= Size() - offset;
    }
    template <typename T> T Get(int64_t offset) const
    {
        T value{};
        if (Has(offset, sizeof(T)))
            memcpy(&value, &data[(size_t)offset], sizeof(T));
        else
            bad = true;
        return value;
    }
    template <typename T> void Set(int64_t offset, T value)
    {
        if (Has(offset, sizeof(T)))
            memcpy(&data[(size_t)offset], &value, sizeof(T));
        else
            bad = true;
    }
    int Int(int64_t offset) const { return Get<int32_t>(offset); }
    int Short(int64_t offset) const { return Get<uint16_t>(offset); }
    int Byte(int64_t offset) const { return Get<uint8_t>(offset); }

    // Offsets in v16 and up are 16 bits, the lowest bit means "times 16"
    int Packed(int64_t offset) const
    {
        const int value = Short(offset);
        return (value & 0xFFFE) << (4 * (value & 1));
    }
    int Count(int64_t offset) const
    {
        const int value = Int(offset);
        if (value >= 0 && value <= kMaxCount)
            return value;
        bad = true;
        return 0;
    }
    // Only printable characters, so a broken file can't mess with the console
    std::string String(int64_t offset, int maxLength = 260) const
    {
        std::string text;
        for (int i = 0; i < maxLength && Has(offset + i, 1); ++i)
        {
            const uint8_t c = data[(size_t)(offset + i)];
            if (!c)
                break;
            text += (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
        return text;
    }
};

bool ReadBlob(const std::string& path, Blob& blob)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    bool ok = fseek(f, 0, SEEK_END) == 0;
    const long size = ok ? ftell(f) : -1;
    ok = size >= 0 && fseek(f, 0, SEEK_SET) == 0;
    if (ok && size > 0)
    {
        blob.data.resize((size_t)size);
        ok = fread(blob.data.data(), 1, blob.data.size(), f) == blob.data.size();
    }
    fclose(f);
    return ok;
}

bool WriteBlob(const std::string& path, const Blob& blob)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = fwrite(blob.data.data(), 1, blob.data.size(), f) == blob.data.size();
    return fclose(f) == 0 && ok;
}

std::string VGPath(const std::string& rmdlPath)
{
    const size_t slash = rmdlPath.find_last_of("\\/");
    const size_t dot = rmdlPath.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return rmdlPath + ".vg";
    return rmdlPath.substr(0, dot) + ".vg";
}

//-----------------------------------------------------------------------------
// Version
//-----------------------------------------------------------------------------
enum Layout
{
    LAYOUT_V8,      // v8 to v12, this is also what studiormdl writes
    LAYOUT_V12_1,   // v12.1 to v13.1
    LAYOUT_V14,     // v14 to v15, 8 bytes were added after activitylistversion
    LAYOUT_PACKED,  // v16 and up, no IDST magic and 16-bit offsets
};

struct Version
{
    Layout layout = LAYOUT_V8;
    int headerSize = 0;
    std::string name;
    std::string season;
    std::string note;
};

// No version number is stored past "54", so it has to be told from the header
// size. The source filename comes right after the header, or the bones do when
// there is no filename.
bool FindVersion(const Blob& mdl, Version& v)
{
    if (mdl.Size() < 244)
        return false;

    if (memcmp(mdl.data.data(), "IDST", 4) != 0)
    {
        const int bones = mdl.Packed(118);
        v.layout = LAYOUT_PACKED;
        if (mdl.Packed(216) == 244 || bones == 244)
        {
            v.headerSize = 244;
            v.name = "v19.2 or newer";
            v.season = "late 2025 or newer (exact season not known)";
        }
        else if (mdl.Packed(200) == 228 || bones == 228)
        {
            v.headerSize = 228;
            v.name = "v17 to v19.1";
            v.season = "18 or newer";
            v.note = "v17 to v19.1 share one header, the file does not say which one it is";
        }
        else if (mdl.Packed(200) == 224 || bones == 224)
        {
            v.headerSize = 224;
            v.name = "v16";
            v.season = "15 to 17";
        }
        else
            return false;
        return true;
    }

    if (mdl.Int(4) != 54)
        return false;

    const int bones = mdl.Int(164);
    auto isSize = [&](int filenameField, int size)
    {
        if (mdl.Int(filenameField) != size && bones != size)
            return false;
        v.headerSize = size;
        return true;
    };

    if (isSize(388, 548))
    {
        v.layout = LAYOUT_V8;
        v.name = "v8 to v12";
        v.season = "0 to 6";
        v.note = "v8 = S0-1, v9 = S2, v10 = S3-4, v11 = S5, v12 = S6. They share one header, the file does not say which one it is";
        if (mdl.Int(388) != 548)
            v.note += ".\n     It has no source filename, so it was most likely made by studiormdl or rmdlconv, those write v10";
    }
    else if (isSize(404, 520))
    {
        v.layout = LAYOUT_V12_1;
        v.name = "v12.1";
        v.season = "7 to 8";
    }
    else if (isSize(408, 524))
    {
        v.layout = LAYOUT_V12_1;
        v.name = "v12.2";
        v.season = "9 to 11";
    }
    else if (isSize(408, 532))
    {
        v.layout = LAYOUT_V12_1;
        v.name = "v12.4";
        v.season = "around 11 (not confirmed)";
    }
    else if (isSize(408, 536))
    {
        v.layout = LAYOUT_V12_1;
        v.name = "v12.5 or v13";
        v.season = "around 12";
        v.note = "v12.5 and v13 share one header, the file does not say which one it is";

        // Models are 4 bytes larger in v13.1
        const int numBodyParts = mdl.Count(236);
        const int bodyParts = mdl.Int(240);
        int numModels = 0;
        for (int i = 0; i < numBodyParts && !mdl.bad; ++i)
            numModels += mdl.Count(bodyParts + 16LL * i + 4);
        if (numModels > 0 && mdl.Int((int64_t)bodyParts + mdl.Int(bodyParts + 12LL) + 80) / numModels == 116)
        {
            v.name = "v13.1";
            v.season = "around 12 to 13 (not confirmed)";
            v.note.clear();
        }
    }
    else if (isSize(416, 544))
    {
        v.layout = LAYOUT_V14;
        v.name = "v14 to v15";
        v.season = "13.1 to 14";
        v.note = "v14 = S13.1, v14.1 = S14. They share one header, the file does not say which one it is";

        // Node names moved in v14.1
        const int nodeNames = mdl.Int(268);
        if (mdl.Int(260) > 0 && mdl.Has(nodeNames, 4))
        {
            const int64_t end = (int64_t)mdl.Int(nodeNames) + nodeNames;
            const bool newer = end < mdl.Int(80);
            v.name = newer ? "v14.1 or v15" : "v14";
            v.season = newer ? "14" : "13.1";
            v.note.clear();
        }
    }
    else
        return false;

    return true;
}

//-----------------------------------------------------------------------------
// Vertex groups (.vg)
//-----------------------------------------------------------------------------
struct MeshStats
{
    int index = 0;
    int64_t tris = 0, verts = 0, vertBytes = 0, indexBytes = 0;
};

struct LODStats
{
    int level = 0;
    float switchPoint = 0;
    std::vector<MeshStats> meshes;
};

struct Group
{
    int64_t offset = 0;  // in the .vg
    int64_t size = 0;    // in the .vg
};

const int VG1_HEADER = 224, VG1_MESH = 72, VG1_LOD = 8, VG1_STRIP = 35, VG1_WEIGHT = 16, VG1_UNKNOWN = 48;

bool IsVG1(const Blob& vg)
{
    return vg.Size() >= VG1_HEADER && !memcmp(vg.data.data(), "0tVG", 4) &&
        vg.Int(4) == 1 && vg.Get<int64_t>(16) == VG1_HEADER;
}

// indices is at most 56 bits and the other two 32 bits, vertSize is limited so
// that the sizes can't overflow
void AddMesh(LODStats& lod, int index, int64_t verts, int64_t vertSize, int64_t indices)
{
    vertSize = vertSize < 0 || vertSize > 1024 ? 0 : vertSize;
    if (verts <= 0)
        return; // the slot is kept in every LOD, it is empty when this LOD doesn't use it
    MeshStats mesh;
    mesh.index = index;
    mesh.verts = verts;
    mesh.vertBytes = verts * vertSize;
    mesh.tris = indices / 3;
    mesh.indexBytes = indices * 2;
    lod.meshes.push_back(mesh);
}

// v8 to v12: one block with every LOD in it
bool ReadVG1(const Blob& vg, std::vector<LODStats>& lods)
{
    if (!IsVG1(vg))
        return false;
    const int64_t meshOffset = vg.Get<int64_t>(32), meshCount = vg.Get<int64_t>(40);
    const int64_t lodOffset = vg.Get<int64_t>(112), lodCount = vg.Get<int64_t>(120);
    if (meshCount < 0 || meshCount > kMaxCount || lodCount < 0 || lodCount > 8)
        return false;
    for (int i = 0; i < (int)lodCount; ++i)
    {
        const int64_t lodPos = lodOffset + VG1_LOD * i;
        const int first = vg.Short(lodPos), count = vg.Short(lodPos + 2);
        LODStats lod;
        lod.level = i;
        lod.switchPoint = vg.Get<float>(lodPos + 4);
        if (first + count > meshCount)
            return false;
        for (int m = 0; m < count; ++m)
        {
            const int64_t mesh = meshOffset + (int64_t)VG1_MESH * (first + m);
            AddMesh(lod, m, vg.Get<uint32_t>(mesh + 16), vg.Get<uint32_t>(mesh + 12), vg.Int(mesh + 36));
        }
        lods.push_back(lod);
    }
    return !vg.bad;
}

// v12.1 and up: one block for each group of LODs. Offsets start at their own field.
bool ReadVGGroup(const Blob& vg, const Group& group, Layout layout, std::vector<LODStats>& lods)
{
    const bool packed = layout == LAYOUT_PACKED;
    const int meshSize = packed ? 48 : layout == LAYOUT_V14 ? 112 : 96;
    const int64_t base = group.offset;
    if (!packed && (!vg.Has(base, 32) || memcmp(&vg.data[(size_t)base], "0tVG", 4) != 0))
        return false;

    const int lodCount = packed ? vg.Byte(base + 1) : vg.Int(base + 12);
    const int64_t lodOffset = packed ? base + 4 + vg.Get<uint32_t>(base + 4)
                                     : base + 24 + vg.Get<int64_t>(base + 24);
    if (lodCount < 0 || lodCount > 8)
        return false;
    for (int i = 0; i < lodCount && !vg.bad; ++i)
    {
        LODStats lod;
        int meshCount;
        int64_t meshes;
        if (packed)
        {
            const int64_t pos = lodOffset + 8 * i;
            meshCount = vg.Byte(pos);
            lod.level = vg.Byte(pos + 2);
            meshes = pos + 4 + vg.Get<uint32_t>(pos + 4);
        }
        else
        {
            const int64_t pos = lodOffset + 24 * i;
            meshCount = vg.Byte(pos + 8);
            lod.level = vg.Byte(pos + 10);
            lod.switchPoint = vg.Get<float>(pos + 12);
            meshes = pos + 16 + vg.Get<int64_t>(pos + 16);
        }
        for (int m = 0; m < meshCount && !vg.bad; ++m)
        {
            const int64_t mesh = meshes + (int64_t)meshSize * m;
            if (packed)
                AddMesh(lod, m, vg.Get<uint32_t>(mesh + 8), vg.Short(mesh + 12), vg.Get<uint32_t>(mesh + 20) & 0x0FFFFFFF);
            else
                AddMesh(lod, m, vg.Int(mesh + 12), vg.Int(mesh + 8), vg.Get<int64_t>(mesh + 24) & 0x00FFFFFFFFFFFFFFLL);
        }
        lods.push_back(lod);
    }
    return !vg.bad;
}

void PrintLOD(const LODStats& lod, const std::vector<std::string>& meshMaterials)
{
    MeshStats total;
    for (const MeshStats& mesh : lod.meshes)
    {
        total.tris += mesh.tris;
        total.verts += mesh.verts;
        total.vertBytes += mesh.vertBytes;
        total.indexBytes += mesh.indexBytes;
    }
    printf("LOD:%d\n", lod.level);
    printf("    switch point: %g\n", lod.switchPoint);
    printf("    actual tris: %lld\n", (long long)total.tris);
    printf("    verts: %lld\n", (long long)total.verts);
    printf("    geometry memory: %lld bytes (%lld vertex, %lld index)\n",
        (long long)(total.vertBytes + total.indexBytes), (long long)total.vertBytes, (long long)total.indexBytes);
    printf("    %d batch(es):\n", (int)lod.meshes.size());
    for (const MeshStats& mesh : lod.meshes)
    {
        printf("        mesh %d: %lld tris, %lld verts", mesh.index, (long long)mesh.tris, (long long)mesh.verts);
        if (mesh.index < (int)meshMaterials.size())
            printf(", %s", meshMaterials[mesh.index].c_str());
        printf("\n");
    }
}

// Calls func(mesh offset) for every mesh of a v8 to v12 model, in .vg order
template <typename Func> bool ForEachMeshV8(const Blob& mdl, Func func)
{
    const int numBodyParts = mdl.Count(236);
    const int64_t bodyParts = mdl.Int(240);
    for (int i = 0; i < numBodyParts && !mdl.bad; ++i)
    {
        const int64_t bodyPart = bodyParts + 16LL * i;
        const int numModels = mdl.Count(bodyPart + 4);
        for (int j = 0; j < numModels && !mdl.bad; ++j)
        {
            const int64_t model = bodyPart + mdl.Int(bodyPart + 12) + 136LL * j;
            const int numMeshes = mdl.Count(model + 76);
            const int64_t meshes = model + mdl.Int(model + 80);
            for (int k = 0; k < numMeshes && !mdl.bad; ++k)
                func(meshes + 92LL * k);
        }
    }
    return !mdl.bad;
}
} // namespace

//-----------------------------------------------------------------------------
// -rmdlreport
//-----------------------------------------------------------------------------
int R5_ReportRMDL(const char* path)
{
    Blob mdl;
    if (!ReadBlob(path, mdl))
    {
        printf("ERROR: can't open '%s'\n", path);
        return 1;
    }

    Version v;
    if (!FindVersion(mdl, v))
    {
        if (mdl.Size() >= 8 && !memcmp(mdl.data.data(), "IDST", 4) && mdl.Int(4) != 54)
        {
            const int version = mdl.Int(4);
            const char* game = version == 53 ? "Titanfall 2" : version == 52 ? "Titanfall" :
                (version >= 44 && version <= 49) ? "Source engine" : "unknown game";
            printf("ERROR: '%s' is not an Apex Legends model, it is studio version %d (%s)\n", path, version, game);
        }
        else
            printf("ERROR: '%s' is not an Apex Legends model, or it is damaged\n", path);
        return 1;
    }

    const bool packed = v.layout == LAYOUT_PACKED;
    const int shift = v.layout == LAYOUT_V14 ? 8 : 0;

    printf("RMDL Report: %s\n", path);
    printf("------------------\n");
    printf("Version: %s\n", v.name.c_str());
    printf("Season: %s\n", v.season.c_str());
    if (!v.note.empty())
        printf("    (%s)\n", v.note.c_str());

    const int flags = mdl.Int(packed ? 0 : 156);
    const int hull = packed ? 68 : 108;
    const int numBones = packed ? mdl.Short(116) : mdl.Int(160);
    const int numSequences = packed ? mdl.Short(122) : mdl.Int(192);
    const int numAttachments = packed ? mdl.Byte(131) : mdl.Int(244 + shift);
    const int numHitboxSets = packed ? mdl.Byte(54) : mdl.Int(176);
    const int numTextures = packed ? mdl.Short(144) : mdl.Count(208 + shift);
    const int64_t textures = packed ? mdl.Packed(146) : mdl.Int(212 + shift);
    const int numSkins = packed ? mdl.Short(150) : mdl.Int(228 + shift);
    const int numBodyParts = packed ? mdl.Short(154) : mdl.Count(236 + shift);
    const int64_t bodyParts = packed ? mdl.Packed(156) : mdl.Int(240 + shift);

    printf("Name: %s\n", mdl.String(packed ? mdl.Packed(8) : mdl.Int(12)).c_str());
    printf("Type: %s\n", (flags & 0x10) ? "static prop" : "dynamic");
    printf("Size: %lld bytes\n", (long long)mdl.Size());
    printf("Hull: (%g %g %g) to (%g %g %g)\n",
        mdl.Get<float>(hull), mdl.Get<float>(hull + 4), mdl.Get<float>(hull + 8),
        mdl.Get<float>(hull + 12), mdl.Get<float>(hull + 16), mdl.Get<float>(hull + 20));
    printf("Bones: %d\n", numBones);
    printf("Sequences: %d\n", numSequences);
    printf("Attachments: %d\n", numAttachments);
    printf("Hitbox sets: %d\n", numHitboxSets);
    printf("Skins: %d\n", numSkins);

    printf("Body parts: %d\n", numBodyParts);
    for (int i = 0; i < numBodyParts && !mdl.bad; ++i)
    {
        const int64_t bodyPart = bodyParts + 16LL * i;
        const int name = packed ? mdl.Packed(bodyPart) : mdl.Int(bodyPart);
        printf("    %s: %d model(s)\n", mdl.String(bodyPart + name).c_str(), mdl.Int(bodyPart + (packed ? 8 : 4)));
    }

    // v16 and up only have the material GUIDs, not the names
    std::vector<std::string> materials;
    printf("Materials: %d\n", numTextures);
    for (int i = 0; i < numTextures && !mdl.bad; ++i)
    {
        const int64_t texture = textures + (packed ? 8LL : 12LL) * i;
        char guid[32];
        snprintf(guid, sizeof(guid), "0x%016llX", (unsigned long long)mdl.Get<uint64_t>(texture + (packed ? 0 : 4)));
        std::string name = packed ? guid : mdl.String(texture + mdl.Int(texture));
        if (name.empty())
            name = guid;
        printf("    %s\n", name.c_str());
        materials.push_back(name);
    }

    if (mdl.bad)
    {
        printf("ERROR: '%s' is damaged, it points outside of the file\n", path);
        return 1;
    }

    //
    // LODs
    //
    std::vector<Group> groups;
    std::vector<float> switchPoints;
    if (v.layout != LAYOUT_V8)
    {
        int64_t groupPos, lodPos;
        int numGroups, numLods;
        if (packed)
        {
            const int field = v.headerSize == 244 ? 196 : 180;
            groupPos = field + mdl.Packed(field);
            numGroups = mdl.Short(field + 2);
            lodPos = field + 4 + mdl.Packed(field + 4);
            numLods = mdl.Short(field + 6);
        }
        else
        {
            const int field = 372 + shift;
            groupPos = (int64_t)field + mdl.Int(field);
            numGroups = mdl.Count(field + 4);
            lodPos = (int64_t)field + 8 + mdl.Int(field + 8);
            numLods = mdl.Count(field + 12);
        }
        int64_t next = 0;
        for (int i = 0; i < numGroups && !mdl.bad; ++i)
        {
            const int64_t pos = groupPos + 16LL * i;
            Group group;
            if (packed)
            {
                // The .vg has the unpacked groups one after another
                group.offset = next;
                group.size = mdl.Int(pos + 8);
                next += group.size;
            }
            else
            {
                group.offset = mdl.Int(pos);
                group.size = mdl.Int(pos + 4);
            }
            groups.push_back(group);
        }
        for (int i = 0; i < numLods && !mdl.bad; ++i)
            switchPoints.push_back(mdl.Get<float>(packed ? lodPos + 4LL * i : lodPos + 16LL * i + 8));
        if (mdl.bad)
        {
            printf("ERROR: '%s' is damaged, its LOD table points outside of the file\n", path);
            return 1;
        }
        printf("LODs: %d\n", numLods);
    }

    const std::string vgPath = VGPath(path);
    Blob vg;
    if (!ReadBlob(vgPath, vg))
    {
        printf("\nNo '%s' found, it is needed for the LOD stats.\n", vgPath.c_str());
        for (size_t i = 0; i < switchPoints.size(); ++i)
            printf("LOD:%d\n    switch point: %g\n", (int)i, switchPoints[i]);
        return 0;
    }

    std::vector<LODStats> lods;
    bool ok = true;
    if (v.layout == LAYOUT_V8)
    {
        ok = ReadVG1(vg, lods);
        if (ok)
            printf("LODs: %d\n", (int)lods.size());
    }
    else
    {
        for (const Group& group : groups)
            ok = ok && vg.Has(group.offset, group.size) && ReadVGGroup(vg, group, v.layout, lods);
        for (LODStats& lod : lods)
            if (lod.level < (int)switchPoints.size())
                lod.switchPoint = switchPoints[lod.level];
    }

    if (!ok)
    {
        printf("ERROR: '%s' does not match this model, or it is compressed\n", vgPath.c_str());
        return 1;
    }

    std::vector<std::string> meshMaterials;
    if (v.layout == LAYOUT_V8)
    {
        ForEachMeshV8(mdl, [&](int64_t mesh)
        {
            const int material = mdl.Int(mesh);
            meshMaterials.push_back(material >= 0 && material < (int)materials.size() ? materials[material] : "no material");
        });
    }

    printf("\nPerformance Stats: %s (%lld bytes)\n", vgPath.c_str(), (long long)vg.Size());
    printf("------------------\n");
    for (const LODStats& lod : lods)
        PrintLOD(lod, meshMaterials);
    return 0;
}

//-----------------------------------------------------------------------------
// -stripmodel
//-----------------------------------------------------------------------------
int R5_StripRMDL(const char* path)
{
    Blob mdl, vg;
    if (!ReadBlob(path, mdl))
    {
        printf("ERROR: can't open '%s'\n", path);
        return 1;
    }
    Version v;
    if (!FindVersion(mdl, v))
    {
        printf("ERROR: '%s' is not an Apex Legends model, or it is damaged\n", path);
        return 1;
    }
    if (v.layout != LAYOUT_V8)
    {
        printf("ERROR: '%s' is %s, only v8 to v12 models can be stripped\n", path, v.name.c_str());
        return 1;
    }
    const std::string vgPath = VGPath(path);
    if (!ReadBlob(vgPath, vg))
    {
        printf("ERROR: can't open '%s'\n", vgPath.c_str());
        return 1;
    }
    std::vector<LODStats> lods;
    if (!ReadVG1(vg, lods) || lods.empty())
    {
        printf("ERROR: '%s' is not a v8 to v12 .vg, or it is damaged\n", vgPath.c_str());
        return 1;
    }
    if (lods.size() == 1)
    {
        printf("'%s' has only 1 LOD, there is nothing to strip.\n", path);
        return 0;
    }

    //
    // Copy the data of every LOD 0 mesh and move its offsets
    //
    const int64_t meshOffset = vg.Get<int64_t>(32), indexOffset = vg.Get<int64_t>(48), vertOffset = vg.Get<int64_t>(64);
    const int64_t extraOffset = vg.Get<int64_t>(80), weightOffset = vg.Get<int64_t>(128), stripOffset = vg.Get<int64_t>(144);
    const int64_t lodOffset = vg.Get<int64_t>(112);
    const int64_t stateOffset = vg.Get<int64_t>(16), stateCount = vg.Get<int64_t>(24);
    const int firstMesh = vg.Short(lodOffset), meshCount = vg.Short(lodOffset + 2);

    typedef std::vector<uint8_t> Bytes;
    Bytes states, meshes, indices, verts, extra, weights, strips;
    auto copy = [&](Bytes& out, int64_t offset, int64_t bytes)
    {
        // The meshes don't share data, so no section can end up larger than the file
        if (!vg.Has(offset, bytes) || (int64_t)out.size() + bytes > vg.Size())
            vg.bad = true;
        else
            out.insert(out.end(), vg.data.begin() + (size_t)offset, vg.data.begin() + (size_t)(offset + bytes));
    };

    copy(states, stateOffset, stateCount);
    for (int i = 0; i < meshCount && !vg.bad; ++i)
    {
        const int64_t mesh = meshOffset + (int64_t)VG1_MESH * (firstMesh + i);
        Blob header;
        if (!vg.Has(mesh, VG1_MESH))
        {
            vg.bad = true;
            break;
        }
        header.data.assign(vg.data.begin() + (size_t)mesh, vg.data.begin() + (size_t)mesh + VG1_MESH);
        const int64_t vertStart = header.Get<uint32_t>(8), vertSize = header.Get<uint32_t>(12), vertCount = header.Get<uint32_t>(16);

        if (vertSize > 1024)
        {
            vg.bad = true;
            break;
        }

        header.Set<uint32_t>(8, (uint32_t)verts.size());
        copy(verts, vertOffset + vertStart, vertSize * vertCount);

        const int extraStart = header.Int(24);
        header.Set<int32_t>(24, (int32_t)extra.size());
        copy(extra, extraOffset + extraStart, header.Int(28));

        const int64_t indexStart = header.Int(32);
        header.Set<int32_t>(32, (int32_t)(indices.size() / 2));
        copy(indices, indexOffset + indexStart * 2, (int64_t)header.Int(36) * 2);

        const int64_t weightStart = header.Int(40);
        header.Set<int32_t>(40, (int32_t)(weights.size() / VG1_WEIGHT));
        copy(weights, weightOffset + weightStart * VG1_WEIGHT, (int64_t)header.Int(44) * VG1_WEIGHT);

        const int64_t stripStart = header.Int(48);
        header.Set<int32_t>(48, (int32_t)(strips.size() / VG1_STRIP));
        copy(strips, stripOffset + stripStart * VG1_STRIP, (int64_t)header.Int(52) * VG1_STRIP);

        meshes.insert(meshes.end(), header.data.begin(), header.data.end());
    }
    if (vg.bad)
    {
        printf("ERROR: '%s' is damaged, it points outside of the file\n", vgPath.c_str());
        return 1;
    }

    //
    // Same section order as R5_WriteVGFile
    //
    Blob out;
    out.data.assign(vg.data.begin(), vg.data.begin() + VG1_HEADER);
    auto section = [&](int field, const Bytes& bytes, int64_t count)
    {
        out.Set<int64_t>(field, out.Size());
        out.Set<int64_t>(field + 8, count);
        out.data.insert(out.data.end(), bytes.begin(), bytes.end());
    };
    Bytes lodHeader(VG1_LOD);
    memcpy(lodHeader.data(), &vg.data[(size_t)lodOffset], VG1_LOD);
    lodHeader[0] = lodHeader[1] = 0; // first mesh

    section(16, states, stateCount);
    section(32, meshes, meshCount);
    section(48, indices, indices.size() / 2);
    section(64, verts, verts.size());
    section(80, extra, extra.size());
    section(96, Bytes((size_t)meshCount * VG1_UNKNOWN), meshCount);
    section(112, lodHeader, 1);
    section(128, weights, weights.size() / VG1_WEIGHT);
    section(144, strips, strips.size() / VG1_STRIP);
    out.Set<int32_t>(12, (int32_t)out.Size());

    //
    // Models with a single LOD repeat its vertex count for the unused LODs
    //
    int mdlMeshes = 0;
    const bool meshesOk = ForEachMeshV8(mdl, [&](int64_t mesh)
    {
        const int vertCount = mdl.Int(mesh + 52);
        for (int i = 1; i < 8; ++i)
            mdl.Set<int32_t>(mesh + 52 + 4 * i, vertCount);
        ++mdlMeshes;
    });
    if (!meshesOk || mdl.bad || mdlMeshes != meshCount)
    {
        printf("ERROR: '%s' does not match '%s'\n", vgPath.c_str(), path);
        return 1;
    }

    const std::string mdlOut = std::string(path) + ".strip", vgOut = vgPath + ".strip";
    if (!WriteBlob(vgOut, out) || !WriteBlob(mdlOut, mdl))
    {
        printf("ERROR: Failed to save '%s'!\n", mdlOut.c_str());
        return 1;
    }

    printf("Stripped %d LOD(s) from '%s'.\n", (int)lods.size() - 1, path);
    printf("    .vg: %lld -> %lld bytes\n", (long long)vg.Size(), (long long)out.Size());
    printf("    Written: %s\n    Written: %s\n", mdlOut.c_str(), vgOut.c_str());
    return 0;
}
