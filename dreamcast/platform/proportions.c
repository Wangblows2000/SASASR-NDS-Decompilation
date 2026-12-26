/* Sizes of the characters and enemies. The models of the original do not agree with each other: Big is as small as
 * Knuckles, the rocket of the ChuChus is the widest vehicle, Tails sits higher than anyone in a car and a crab is twice
 * as wide as Sonic's car. Their size is corrected here when they are drawn, in the menus too. Driving and the contact
 * between racers are unchanged; the reach of an enemy follows its visible size, because the game takes it from the model. */
#include "engine/Model/Model.h"
#include "engine/Model/ModelData.h"

typedef struct { const char *folder; u8 rest[0x14]; } CharacterInfo;
extern CharacterInfo kCharacters[];

#define ONE 4096
#define NUM_CHARACTERS 20
#define PERCENT(n) ((n) * ONE / 100)

static const u8 kCharacterSize[NUM_CHARACTERS] = {
    [0] = 100,      /* Sonic */
    [1] = 78,       /* Tails */
    [2] = 100,      /* Amigo */
    [3] = 100,      /* Mobo and Robo */
    [4] = 92,       /* Alex Kidd */
    [5] = 100,      /* Ryo */
    [6] = 100,      /* Shadow */
    [7] = 104,      /* Knuckles */
    [8] = 100,      /* Eggman */
    [9] = 155,      /* Big */
    [10] = 92,      /* Amy */
    [11] = 100,     /* Opa-Opa */
    [12] = 95,      /* Ulala */
    [13] = 85,      /* Billy Hatcher */
    [14] = 80,      /* AiAi */
    [15] = 105,     /* B.D. Joe */
    [16] = 88,      /* Zobio and Zobiko */
    [17] = 105,     /* Jacky and Akira */
    [18] = 62,      /* ChuChus */
    [19] = 105,     /* Beat */
};
static const struct { const char *name; u8 size; } kEnemy[] = {
    { "crab_ld_1", 62 }, { "Crow_LD1", 65 }, { "CHOPPER_LD1", 75 }, { "GENERIC_ROBO02", 75 }, { "ZOMBIE_BOB", 68 },
};
#define NUM_ENEMIES (sizeof kEnemy / sizeof kEnemy[0])

static fx32 size_of(const Model *m)
{
    static u32 character[NUM_CHARACTERS], enemy[NUM_ENEMIES];
    static u8 ready;
    if (!ready) {
        NameHash h;
        for (int i = 0; i < NUM_CHARACTERS; i++) character[i] = NameHash_FromString(&h, (const s8 *)kCharacters[i].folder);
        for (u32 i = 0; i < NUM_ENEMIES; i++) enemy[i] = NameHash_FromString(&h, (const s8 *)kEnemy[i].name);
        ready = 1;
    }
    if (m->lods == NULL || m->lods[0].data == NULL) return ONE;
    const ModelData *d = m->lods[0].data;
    for (int i = 0; i < NUM_CHARACTERS; i++) if (d->package.hash == character[i]) return PERCENT(kCharacterSize[i]);
    for (u32 i = 0; i < NUM_ENEMIES; i++) if (d->name.hash == enemy[i]) return PERCENT(kEnemy[i].size);
    return ONE;
}

/* The game places exhaust flames and other effects at the nodes of the model while it is drawn: tell it the corrected
 * places. The first of the two offsets below is that of the flames from the body (Racer.flame..., see
 * Racer_AnimateModelPart), so it changes with the size as well. */
typedef void PartFunc(void *racer, u32 hash, const VecFx32 *pos, s32 unused, u16 *x, u16 *y, u16 *z);
void Racer_AnimateModelPart(void *racer, u32 hash, const VecFx32 *pos, s32 unused, u16 *x, u16 *y, u16 *z);
static fx32 sSize;

static void scaled(VecFx32 *out, const VecFx32 *v, fx32 s)
{
    out->x = (s64)v->x * s >> 12;
    out->y = (s64)v->y * s >> 12;
    out->z = (s64)v->z * s >> 12;
}

static void animate_part(void *racer, u32 hash, const VecFx32 *pos, s32 unused, u16 *x, u16 *y, u16 *z)
{
    VecFx32 *offset = (VecFx32 *)((u8 *)racer + 0x788), keep = *offset, p;
    scaled(&p, pos, sSize);
    scaled(offset, &keep, sSize);
    Racer_AnimateModelPart(racer, hash, &p, unused, x, y, z);
    *offset = keep;
}

void __real_Model_Draw(Model *m, s32 unused, s32 depth);
void __wrap_Model_Draw(Model *m, s32 unused, s32 depth)
{
    fx32 s = size_of(m);
    if (s == ONE) {
        __real_Model_Draw(m, unused, depth);
        return;
    }
    VecFx32 *scale = m->scale, v;
    PartFunc **part = (PartFunc **)&m->unk_7c, *keep = *part;
    scaled(&v, scale, s);
    m->scale = &v;
    sSize = s;
    if (keep == Racer_AnimateModelPart) *part = animate_part;
    __real_Model_Draw(m, unused, depth);
    *part = keep;
    m->scale = scale;
}

BOOL __real_Model_GetBounds(Model *m, VecFx32 *centre, fx32 *radius, u32 *range);
BOOL __wrap_Model_GetBounds(Model *m, VecFx32 *centre, fx32 *radius, u32 *range)
{
    if (!__real_Model_GetBounds(m, centre, radius, range)) return FALSE;
    fx32 s = size_of(m);
    if (s != ONE) {
        const VecFx32 *at = m->position;
        VecFx32 d = { centre->x - at->x, centre->y - at->y, centre->z - at->z };
        scaled(&d, &d, s);
        centre->x = at->x + d.x;
        centre->y = at->y + d.y;
        centre->z = at->z + d.z;
        *radius = (s64)*radius * s >> 12;
    }
    return TRUE;
}
