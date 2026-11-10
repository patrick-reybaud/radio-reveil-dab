/* Stockage du simulateur : un fichier par clé dans $RADIO_SIM_DIR ou ~/.radio-reveil-sim. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "storage_backend.h"

static void path_for(store_key_t key, char *buf, size_t n)
{
    const char *dir = getenv("RADIO_SIM_DIR");
    char def[512];
    if (!dir) {
        snprintf(def, sizeof(def), "%s/.radio-reveil-sim", getenv("HOME") ? getenv("HOME") : ".");
        dir = def;
    }
    mkdir(dir, 0755);
    snprintf(buf, n, "%s/store_%d.bin", dir, (int)key);
}

size_t storage_read(store_key_t key, void *buf, size_t max)
{
    char path[600];
    path_for(key, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, max, f);
    fclose(f);
    return n;
}

bool storage_write(store_key_t key, const void *buf, size_t len)
{
    char path[600], tmp[610];
    path_for(key, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(buf, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    return ok && rename(tmp, path) == 0;
}
