// ViceHook SDK: value types of the GTA VI script VM.
//
// Every native argument and result is made of 8-byte cells. Entities are
// 16-byte script references and a Vector3 is x,y packed in one cell and z in
// the next, so both take two cells. Plain C too (C11): the same layouts, without the C++ helpers.
#pragma once
#ifdef __cplusplus
#include <cstdint>
#define VH_STATIC_ASSERT static_assert
#else
#include <stdbool.h>
#include <stdint.h>
#define VH_STATIC_ASSERT _Static_assert
#endif

typedef uint64_t Any;      // one raw cell
typedef uint32_t Hash;     // joaat-style 32-bit hash
typedef int BOOL;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#pragma pack(push, 1)
// A script entity reference (ped, vehicle, object, ...). Opaque: compare it,
// store it, pass it back. All zero means "none".
#ifdef __cplusplus
struct Entity {
    uint64_t a = 0, b = 0;
    bool valid() const { return a != 0 || b != 0; }
    bool operator==(const Entity& o) const { return a == o.a && b == o.b; }
    bool operator!=(const Entity& o) const { return !(*this == o); }
};
typedef Entity Ped;
typedef Entity Vehicle;
typedef Entity Object;

struct Vector3 {
    float x = 0, y = 0, z = 0;
    float _w = 0;  // fourth lane of the VM's 16-byte vector; ignored
};
#else
typedef struct Entity { uint64_t a, b; } Entity;
typedef Entity Ped;
typedef Entity Vehicle;
typedef Entity Object;
typedef struct Vector3 { float x, y, z, _w; } Vector3;
#endif
#pragma pack(pop)

VH_STATIC_ASSERT(sizeof(Entity) == 16, "two cells");
VH_STATIC_ASSERT(sizeof(Vector3) == 16, "two cells");
