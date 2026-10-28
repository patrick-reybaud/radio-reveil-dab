/* Base des stations : tableau trié par nom, persistant. */
#include "stations.h"

#include <ctype.h>
#include <string.h>

#include "blob.h"

#define STATIONS_VER 1

typedef struct {
    uint16_t count;
    uint16_t reserved;
    station_t list[STATIONS_MAX];
} station_db_t;

static station_db_t db;

static const struct { char name[4]; uint32_t khz; } band3[] = {
    {"5A", 174928}, {"5B", 176640}, {"5C", 178352}, {"5D", 180064},
    {"6A", 181936}, {"6B", 183648}, {"6C", 185360}, {"6D", 187072},
    {"7A", 188928}, {"7B", 190640}, {"7C", 192352}, {"7D", 194064},
    {"8A", 195936}, {"8B", 197648}, {"8C", 199360}, {"8D", 201072},
    {"9A", 202928}, {"9B", 204640}, {"9C", 206352}, {"9D", 208064},
    {"10A", 209936}, {"10N", 210096}, {"10B", 211648}, {"10C", 213360}, {"10D", 215072},
    {"11A", 216928}, {"11N", 217088}, {"11B", 218640}, {"11C", 220352}, {"11D", 222064},
    {"12A", 223936}, {"12N", 224096}, {"12B", 225648}, {"12C", 227360}, {"12D", 229072},
    {"13A", 230784}, {"13B", 232496}, {"13C", 234208}, {"13D", 235776}, {"13E", 237488},
    {"13F", 239200},
};

const char *dab_channel_name(uint32_t khz)
{
    for (unsigned i = 0; i < sizeof(band3) / sizeof(band3[0]); i++)
        if (band3[i].khz == khz)
            return band3[i].name;
    return "?";
}

/* Comparaison insensible à la casse (ASCII ; les accents restent après les lettres). */
static int label_cmp(const station_t *a, const station_t *b)
{
    for (size_t i = 0; i < sizeof(a->label); i++) {
        int ca = tolower((unsigned char)a->label[i]), cb = tolower((unsigned char)b->label[i]);
        if (ca != cb)
            return ca - cb;
        if (!ca)
            break;
    }
    return (int)a->sid - (int)b->sid;
}

static void sort(void)
{
    for (int i = 1; i < db.count; i++) {        /* insertion : liste courte, souvent déjà triée */
        station_t s = db.list[i];
        int j = i - 1;
        while (j >= 0 && label_cmp(&db.list[j], &s) > 0) {
            db.list[j + 1] = db.list[j];
            j--;
        }
        db.list[j + 1] = s;
    }
}

void stations_init(void)
{
    if (!blob_load(STORE_STATIONS, STATIONS_VER, &db, sizeof(db)) || db.count > STATIONS_MAX)
        memset(&db, 0, sizeof(db));
    for (int i = 0; i < db.count; i++) {
        station_t *st = &db.list[i];
        st->label[sizeof(st->label) - 1] = 0;
        st->short_label[sizeof(st->short_label) - 1] = 0;
        st->ensemble[sizeof(st->ensemble) - 1] = 0;
    }
    sort();
}

int stations_count(void)
{
    return db.count;
}

const station_t *stations_get(int index)
{
    return index >= 0 && index < db.count ? &db.list[index] : NULL;
}

const station_t *stations_find(uint16_t sid)
{
    for (int i = 0; i < db.count; i++)
        if (db.list[i].sid == sid)
            return &db.list[i];
    return NULL;
}

void stations_merge_ensemble(uint16_t eid, const station_t *list, int n)
{
    int w = 0;
    for (int i = 0; i < db.count; i++) {
        if (db.list[i].eid == eid)
            continue;
        bool dup = false;   /* même SId reçu sur ce multiplex : la nouvelle entrée prime */
        for (int k = 0; k < n && !dup; k++)
            dup = list[k].sid == db.list[i].sid;
        if (!dup)
            db.list[w++] = db.list[i];
    }
    for (int k = 0; k < n && w < STATIONS_MAX; k++)
        db.list[w++] = list[k];
    db.count = (uint16_t)w;
    sort();
}

void stations_clear(void)
{
    db.count = 0;
}

void stations_save(void)
{
    blob_save(STORE_STATIONS, STATIONS_VER, &db, sizeof(db));
}
