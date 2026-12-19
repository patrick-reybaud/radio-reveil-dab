#include "fwupdate.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "fw_stage.h"
#include "log.h"
#include "stm32h747i_discovery_qspi.h"
#include "stm32h7xx_hal.h"
#include "task.h"

#define CHUNK 1024u
#define STALL_MS 20000            /* transfert abandonné après ce temps sans données */
#define MODE_IDLE_MS 900000       /* mode arrêté après 15 min sans fichier */
#define TRIAL_LINK_MS 10000       /* à l'essai : liaison tenue aussi longtemps, interface vivante */
#define TRIAL_UI_LOOPS 100        /* tours de la boucle de l'interface pendant ce temps */
#define TRIAL_MAX_MS 90000        /* au-delà, la version est refusée */
#define TRIAL_STUCK_MS 180000     /* à l'essai depuis ce temps, et la tâche de liaison ne donne plus */
#define TRIAL_SILENT_MS 60000     /* signe de vie depuis au moins aussi longtemps : elle est bloquée */

/* Taille de l'application en place : fin de son image en flash (script de lien) */
#ifndef FW_APP_SIZE
extern const uint8_t __image_end[];
#define FW_APP_SIZE ((uint32_t)(__image_end - FW_APP_PTR))
#endif

static struct {
    bool qspi;            /* flash externe initialisée */
    volatile bool preparing, saving;
    volatile bool active;
    uint32_t size, got;
    uint32_t crc_rx;      /* CRC-32 des octets reçus, calculé au fil de l'eau */
    uint32_t last_pct;
    TickType_t last_data;  /* dernier octet reçu : un transfert qui s'arrête est abandonné */
    volatile TickType_t reboot_at;
    volatile bool defer;   /* redémarrage remis : voir fwupdate_defer() */
    char last[48];        /* dernier résultat, pour la console */
    char error[48];       /* dernier échec, pour l'écran */
    /* mode mise à jour, annoncé par le modem */
    bool served;          /* sa page est en ligne */
    bool v2;              /* modem sans point d'accès : la page est sur le réseau de la maison */
    bool no_wifi, wifi_failed;
    char ssid[33], ap_ip[16], lan_ip[16];
    char modem_new[16];   /* version que le modem a confirmée pendant le mode */
    bool modem_trial, modem_refused, modem_boot_old;
    TickType_t mode_since;
    /* version à l'essai */
    volatile bool trial;
    bool can_revert;      /* chargeur récent, et sauvegarde en place */
    bool link_was_up;
    volatile TickType_t last_poll;   /* dernier passage de la tâche de liaison */
    TickType_t link_since;
    uint32_t loops_then;
    fwup_result_t result;
    char result_version[20];
    uint32_t news;
} up;

static uint8_t chunk[CHUNK] __attribute__((aligned(32)));
static char key[12];
static volatile uint32_t ui_loops;

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

static void set_text(char *dst, size_t size, const char *src)
{
    LOCK();
    snprintf(dst, size, "%s", src);
    UNLOCK();
}
#define SET(field, src) set_text(up.field, sizeof up.field, src)

/* Le chargeur en place sait-il remettre la version d'avant ? */
static bool boot_can_revert(void)
{
    const fw_boot_info_t *b = (const fw_boot_info_t *)(FW_BOOT_PTR + FW_INFO_OFFSET);
    return b->magic == FW_BOOT_MAGIC && b->version >= FW_BOOT_VERSION;
}

void fwupdate_mode(bool on)
{
    if (!on) {
        LOCK();
        key[0] = 0;
        up.served = false;
        if (up.active) {    /* le modem va redémarrer : le fichier en cours n'arrivera pas au bout */
            up.active = false;
            snprintf(up.error, sizeof up.error, "mise à jour abandonnée");
        }
        UNLOCK();
        btlink_send("UPDATE OFF");
        LOG("maj", "mode mise à jour arrêté");
        return;
    }
    /* Déjà lancé : garder la clé, le point d'accès du modem est ouvert avec elle */
    if (!key[0]) {
        /* Clé de 10 chiffres, mot de passe du Wi-Fi et jeton de la page. Deux tirages : l'instant de
         * l'appui au cycle d'horloge près, le temps écoulé, l'identifiant de la puce, et ce qu'il
         * reste des tirages précédents. Huit chiffres se cassaient en quelques minutes à partir
         * d'une connexion captée ; dix tiennent bien plus que la durée d'une session. */
        static uint32_t carry = 0x9E3779B9u;
        uint32_t x = DWT->CYCCNT ^ (xTaskGetTickCount() * 2654435761u) ^ HAL_GetUIDw0() ^ carry;
        uint32_t y = (DWT->CYCCNT * 2246822519u) ^ (HAL_GetUIDw1() << 7) ^ (ui_loops * 3266489917u) ^ (carry >> 3);
        for (int i = 0; i < 8; i++) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            y ^= y << 5;
            y ^= y >> 9;
            y ^= y << 7;
            y += x;
        }
        carry = x ^ (y << 1);
        LOCK();
        snprintf(key, sizeof key, "%05lu%05lu", (unsigned long)(x % 100000u), (unsigned long)(y % 100000u));
        up.served = false;
        up.error[0] = up.modem_new[0] = up.lan_ip[0] = 0;
        up.modem_trial = up.modem_refused = false;
        up.v2 = up.no_wifi = up.wifi_failed = false;
        up.mode_since = xTaskGetTickCount();
        UNLOCK();
    }
    char cmd[BL_MSG_MAX];
    snprintf(cmd, sizeof cmd, "UPDATE ON %s", key);
    btlink_send(cmd);
    LOG("maj", "mode mise à jour : clé %s. Le modem annonce ci-dessous son point d'accès Wi-Fi (mot de passe : la "
               "clé) et l'adresse de sa page",
        key);
}

const char *fwupdate_key(void)
{
    return key;
}

void fwupdate_modem_revert(void)
{
    if (key[0])
        btlink_send("UPDATE REVERT");
}

bool fwupdate_busy(void)
{
    return up.preparing || up.active || up.saving || up.reboot_at || up.trial;
}

bool fwupdate_hold(void)
{
    return key[0] || fwupdate_busy();
}

void fwupdate_ui_alive(void)
{
    ui_loops++;
    /* La confirmation et son délai sont tenus par la tâche de liaison. Si c'est elle que la nouvelle
     * version bloque, un redémarrage compte pour un essai. */
    TickType_t now = xTaskGetTickCount();
    if (up.trial && up.can_revert && now > pdMS_TO_TICKS(TRIAL_STUCK_MS) &&
        now - up.last_poll > pdMS_TO_TICKS(TRIAL_SILENT_MS))
        NVIC_SystemReset();
}

void fwupdate_defer(bool defer)
{
    up.defer = defer;
}

void fwupdate_get(fwupdate_info_t *info)
{
    memset(info, 0, sizeof *info);
    LOCK();
    info->phase = up.reboot_at ? FWUP_INSTALLING
                  : up.saving ? FWUP_SAVING
                  : up.preparing ? FWUP_PREPARING
                  : up.active ? FWUP_RECEIVING
                  : !key[0] ? FWUP_OFF
                  : up.served ? FWUP_READY
                              : FWUP_STARTING;
    memcpy(info->key, key, sizeof info->key);
    memcpy(info->ssid, up.ssid, sizeof info->ssid);
    memcpy(info->ap_ip, up.ap_ip, sizeof info->ap_ip);
    memcpy(info->lan_ip, up.lan_ip, sizeof info->lan_ip);
    info->lan_only = up.v2;
    info->no_wifi = up.no_wifi;
    info->wifi_failed = up.wifi_failed;
    info->percent = up.size ? (uint8_t)((uint64_t)up.got * 100u / up.size) : 0;
    memcpy(info->error, up.error, sizeof info->error);
    memcpy(info->modem_new, up.modem_new, sizeof info->modem_new);
    info->modem_trial = up.modem_trial;
    info->modem_refused = up.modem_refused;
    info->modem_boot_old = up.modem_boot_old;
    info->result = up.result;
    memcpy(info->result_version, up.result_version, sizeof info->result_version);
    info->news = up.news;
    UNLOCK();
    info->can_revert = boot_can_revert();
}

void fwupdate_link_up(void)
{
    /* Liaison rétablie : le modem a redémarré, un transfert en cours est perdu */
    if (up.active) {
        up.active = false;
        LOG("maj", "transfert abandonné : le modem a redémarré, à %lu octets", (unsigned long)up.got);
        SET(last, "abandonné (modem redémarré)");
        SET(error, "transfert interrompu");
    }
    if (key[0]) {
        up.mode_since = xTaskGetTickCount();
        char cmd[BL_MSG_MAX];
        snprintf(cmd, sizeof cmd, "UPDATE ON %s", key);
        btlink_send(cmd);
    } else {
        /* Hors mode mise à jour : si le modem y était resté (la radio vient de redémarrer après
         * une mise à jour), il revient au Bluetooth. Sans effet sinon. */
        btlink_send("UPDATE OFF");
    }
}

/* Annonces du modem. À partir de sa version 0.7.0 : « UPDATE V2 » (il n'ouvre pas de point d'accès,
 * sa page est sur le réseau de la maison), puis « UPDATE STA <adresse> » (ou ECHEC : réseau
 * injoignable) ou « UPDATE NOWIFI » (aucun réseau réglé). Avant : « UPDATE AP <réseau> <adresse> »,
 * son point d'accès, et « UPDATE STA <adresse> » s'il connaît aussi le réseau de la maison. Un modem
 * récent envoie encore « UPDATE AP », pour les radios anciennes : il n'en est pas tenu compte après
 * « UPDATE V2 ». Puis « ERR UPDATE <cause> », et pour sa propre mise à jour « UPDATE TRIAL <version> » (version reçue, à
 * l'essai), « UPDATE MODEM OK <version> » (confirmée : la page a été rouverte avec elle),
 * « UPDATE MODEM REFUSED » (l'ancienne est revenue), « UPDATE WARN … » (chargeur sans retour). */
static void mode_event(const char *m)
{
    if (!strncmp(m, "HELLO", 5)) {
        /* Le modem vient de redémarrer. S'il était à l'essai sans avoir été confirmé, c'est que
         * l'ancienne version est revenue ; la version neuve, elle, se réannonce juste après. */
        LOCK();
        if (up.modem_trial) {
            up.modem_trial = false;
            up.modem_refused = true;
        }
        /* ce n'est peut-être plus la même version : il redira comment il sert sa page */
        up.v2 = up.no_wifi = up.wifi_failed = false;
        up.served = false;
        up.lan_ip[0] = 0;
        UNLOCK();
        return;
    }
    if (!strcmp(m, "UPDATE V2")) {
        LOCK();
        up.v2 = true;
        up.served = key[0] && up.lan_ip[0];
        UNLOCK();
        return;
    }
    if (!strcmp(m, "UPDATE NOWIFI")) {
        LOCK();
        up.no_wifi = true;
        up.wifi_failed = false;
        up.lan_ip[0] = 0;
        up.served = up.served && !up.v2;
        UNLOCK();
        return;
    }
    if (!strncmp(m, "UPDATE TRIAL", 12)) {
        LOCK();
        up.modem_trial = true;
        up.modem_refused = false;
        up.modem_new[0] = 0;
        UNLOCK();
        return;
    }
    if (!strcmp(m, "UPDATE MODEM REFUSED")) {
        LOCK();
        up.modem_trial = false;
        up.modem_refused = true;
        UNLOCK();
        return;
    }
    if (!strncmp(m, "UPDATE WARN ", 12)) {
        up.modem_boot_old = true;
        return;
    }
    if (!strncmp(m, "UPDATE AP ", 10)) {
        const char *ip = strrchr(m + 10, ' ');
        if (!ip || up.v2)
            return;
        LOCK();
        snprintf(up.ssid, sizeof up.ssid, "%.*s", (int)(ip - (m + 10)), m + 10);
        snprintf(up.ap_ip, sizeof up.ap_ip, "%s", ip + 1);
        up.served = key[0] != 0;
        UNLOCK();
    } else if (!strncmp(m, "UPDATE STA ", 11)) {
        bool ok = m[11] >= '0' && m[11] <= '9';
        LOCK();
        snprintf(up.lan_ip, sizeof up.lan_ip, "%s", ok ? m + 11 : "");
        up.wifi_failed = !ok;
        up.no_wifi = false;      /* relié ou injoignable : il y a bien un réseau réglé */
        if (up.v2)
            up.served = ok && key[0];
        UNLOCK();
    } else if (!strncmp(m, "UPDATE MODEM OK ", 16)) {
        LOCK();
        snprintf(up.modem_new, sizeof up.modem_new, "%s", m + 16);
        up.modem_trial = up.modem_refused = false;
        UNLOCK();
    } else if (!strncmp(m, "ERR UPDATE ", 11)) {
        SET(error, m + 11);
    }
}

/* Horloge de la flash externe. Le pilote de la carte la met à HCLK / 2, soit 100 MHz ici. Par
 * prudence, cette fonction remplace la sienne et divise par 5 : 40 MHz, bien assez pour ranger
 * 1 Mo. (Le nombre de cycles d'attente de lecture, lui, est dans CM7/Core/Inc/mt25tl01g_conf.h :
 * 10, et non les 8 du modèle de ST, avec lesquels la relecture arrivait décalée de 2 octets.) */
HAL_StatusTypeDef MX_QSPI_Init(QSPI_HandleTypeDef *hQspi, MX_QSPI_Init_t *Config)
{
    hQspi->Instance = QUADSPI;
    hQspi->Init.ClockPrescaler = 4;
    hQspi->Init.FifoThreshold = 1;
    hQspi->Init.SampleShifting = Config->SampleShifting;
    hQspi->Init.FlashSize = Config->FlashSize;
    hQspi->Init.ChipSelectHighTime = QSPI_CS_HIGH_TIME_4_CYCLE;
    hQspi->Init.ClockMode = QSPI_CLOCK_MODE_0;
    hQspi->Init.FlashID = QSPI_FLASH_ID_1;
    hQspi->Init.DualFlash = Config->DualFlashMode;
    return HAL_QSPI_Init(hQspi);
}

static bool qspi_open(void)
{
    if (up.qspi)
        return true;
    BSP_QSPI_Init_t init = {
        .InterfaceMode = BSP_QSPI_QPI_MODE,
        .TransferRate = BSP_QSPI_STR_TRANSFER,   /* le pilote impose le mode double (deux puces) */
    };
    up.qspi = BSP_QSPI_Init(0, &init) == BSP_ERROR_NONE;
    if (!up.qspi)
        BSP_QSPI_DeInit(0);    /* sinon le pilote se croit initialisé et l'essai suivant ne refait rien */
    return up.qspi;
}

/* Le pilote attend lui-même la fin de l'effacement, sans rendre la main (jusqu'à 1 s par bloc au
 * pire). BSP_QSPI_GetStatus() n'est pas utilisé : en mode double puce il lit deux octets dans un
 * tampon d'un seul. */
static bool erase(uint32_t addr, BSP_QSPI_Erase_t size)
{
    return BSP_QSPI_EraseBlock(0, addr, size) == BSP_ERROR_NONE;
}

static bool erase_image(uint32_t addr, uint32_t size)
{
    bool ok = true;
    for (uint32_t a = 0; ok && a < size; a += FWSTAGE_BLOCK) {
        ok = erase(addr + a, BSP_QSPI_ERASE_128K);
        vTaskDelay(1);    /* entre deux blocs, l'interface et le chien de garde reprennent la main */
    }
    return ok;
}

static bool header_read(uint32_t addr, fwstage_hdr_t *h)
{
    return BSP_QSPI_Read(0, (uint8_t *)h, addr, sizeof *h) == BSP_ERROR_NONE && h->magic == FWSTAGE_MAGIC &&
           h->size <= FW_APP_MAX && bl_crc32(0, (const uint8_t *)h, 12) == h->hdr_crc;
}

/* Écrit l'en-tête d'une image ; ses champs d'état restent à l'état effacé */
static bool header_write(uint32_t addr, uint32_t size, uint32_t crc)
{
    fwstage_hdr_t h = {.magic = FWSTAGE_MAGIC, .size = size, .crc = crc};
    h.hdr_crc = bl_crc32(0, (const uint8_t *)&h, 12);
    return BSP_QSPI_Write(0, (uint8_t *)&h, addr, 16) == BSP_ERROR_NONE;
}

/* Écrit un champ d'état de l'image reçue (des bits de 1 à 0, sans effacement) */
static bool state_write(size_t field, uint32_t value)
{
    return BSP_QSPI_Write(0, (uint8_t *)&value, FWSTAGE_HDR_ADDR + field, sizeof value) == BSP_ERROR_NONE;
}

static bool flash_crc(uint32_t addr, uint32_t size, uint32_t *crc)
{
    *crc = 0;
    for (uint32_t off = 0; off < size; off += CHUNK) {
        uint32_t n = size - off < CHUNK ? size - off : CHUNK;
        if (BSP_QSPI_Read(0, chunk, addr + off, n) != BSP_ERROR_NONE)
            return false;
        *crc = bl_crc32(*crc, chunk, n);
        if (off % 0x10000u == 0)
            vTaskDelay(1);    /* l'interface tourne pendant ce temps */
    }
    return true;
}

/* Copie l'application en place dans la sauvegarde. C'est la version à remettre si la suivante ne
 * marche pas : elle vient de prouver qu'elle sait recevoir une mise à jour. Appelée une fois le
 * nouveau fichier reçu et vérifié : un envoi raté laisse la sauvegarde d'avant. */
static bool backup_running(void)
{
    const uint32_t size = FW_APP_SIZE;
    const uint32_t crc = bl_crc32(0, FW_APP_PTR, size);
    uint32_t back;
    fwstage_hdr_t h;
    if (header_read(FWBACKUP_HDR_ADDR, &h) && h.size == size && h.crc == crc &&
        flash_crc(FWBACKUP_IMG_ADDR, size, &back) && back == crc)
        return true;      /* déjà là */
    LOG("maj", "sauvegarde de la version en place (%lu octets)", (unsigned long)size);
    bool ok = erase(FWBACKUP_HDR_ADDR, BSP_QSPI_ERASE_8K) && erase_image(FWBACKUP_IMG_ADDR, size);
    for (uint32_t off = 0; ok && off < size; off += 4096u) {
        uint32_t n = size - off < 4096u ? size - off : 4096u;
        ok = BSP_QSPI_Write(0, (uint8_t *)(uintptr_t)(FW_APP_PTR + off), FWBACKUP_IMG_ADDR + off, n) == BSP_ERROR_NONE;
        vTaskDelay(2);    /* l'écriture occupe le processeur : laisser tourner l'interface */
    }
    return ok && flash_crc(FWBACKUP_IMG_ADDR, size, &back) && back == crc &&
           header_write(FWBACKUP_HDR_ADDR, size, crc);
}

/* ---------------------------------------------------------------- version à l'essai */

static void adopt(void)
{
    if (!up.trial)
        return;
    if (!state_write(offsetof(fwstage_hdr_t, confirmed), FWSTAGE_CONFIRMED)) {
        /* flash externe en panne : un essai par démarrage, sans retenir la radio éveillée */
        LOG("maj", "confirmation impossible : écriture en flash externe refusée");
        up.trial = false;
        return;
    }
    LOCK();
    up.trial = false;
    up.result = FWUP_INSTALLED;
    up.news++;
    UNLOCK();
    LOG("maj", "nouvelle version adoptée");
}

void fwupdate_init(void)
{
    fwstage_hdr_t h, b;
    if (!qspi_open() || !header_read(FWSTAGE_HDR_ADDR, &h) || h.state != FWSTAGE_DONE)
        return;
    /* Version du fichier reçu, pour l'annoncer. Seulement tant que l'image est sûrement celle de
     * l'en-tête : un envoi ultérieur, même raté, la remplace. */
    bool announce = h.revert == FWREVERT_DONE && h.confirmed != FWSTAGE_CONFIRMED;
    if ((announce || fwstage_on_trial(&h)) &&
        BSP_QSPI_Read(0, chunk, FWSTAGE_IMG_ADDR + FW_INFO_OFFSET, sizeof(fw_info_t)) == BSP_ERROR_NONE &&
        ((const fw_info_t *)chunk)->magic == FW_INFO_MAGIC) {
        char v[sizeof up.result_version];
        snprintf(v, sizeof v, "%.19s", ((const fw_info_t *)chunk)->version);
        SET(result_version, v);
    }
    if (h.revert == FWREVERT_DONE) {
        up.result = FWUP_REFUSED;
        if (announce) {
            up.news++;
            state_write(offsetof(fwstage_hdr_t, confirmed), FWSTAGE_CONFIRMED);
            LOG("maj", "la version %s a été refusée : version précédente remise", up.result_version);
        }
    } else if (fwstage_on_trial(&h)) {
        up.can_revert = boot_can_revert() && header_read(FWBACKUP_HDR_ADDR, &b);
        up.trial = true;
        LOG("maj", "nouvelle version à l'essai, démarrage %u sur %u%s", fwstage_tries_used(&h), FWSTAGE_TRIES,
            up.can_revert ? "" : " (sans retour possible : chargeur ancien ou pas de sauvegarde)");
    } else if (fwstage_tries_used(&h)) {     /* sinon : image abîmée, jamais installée */
        up.result = FWUP_INSTALLED;
    }
}

/* Une nouvelle version vaut la peine d'être gardée si l'on pourra la remplacer : l'interface tourne
 * (c'est elle qui lance le mode mise à jour) et le modem répond. */
static void trial_poll(bool link_up)
{
    TickType_t now = xTaskGetTickCount();
    if (link_up && !up.link_was_up) {
        up.link_since = now;
        up.loops_then = ui_loops;
    }
    up.link_was_up = link_up;
    bool settling = link_up && now - up.link_since < pdMS_TO_TICKS(TRIAL_LINK_MS);
    if (link_up && !settling && ui_loops - up.loops_then >= TRIAL_UI_LOOPS) {
        adopt();
    } else if (now > pdMS_TO_TICKS(TRIAL_MAX_MS) && !settling) {   /* une liaison toute neuve a ses 10 s */
        if (!up.can_revert) {
            up.trial = false;    /* rien à remettre : ne pas tenir la radio éveillée pour autant */
            return;
        }
        LOG("maj", "pas de liaison avec le modem : retour à la version précédente");
        state_write(offsetof(fwstage_hdr_t, revert), FWREVERT_REQUESTED);
        vTaskDelay(pdMS_TO_TICKS(50));
        NVIC_SystemReset();
    }
}

/* ---------------------------------------------------------------- réception */

static void reply(const char *text)
{
    SET(last, text);
    if (!strncmp(text, "FILE ERR ", 9))
        SET(error, text + 9);
    LOG("maj", "%s", text);
    btlink_send(text);
}

/* « FILE BEGIN <taille> » : prépare la zone d'attente. L'effacement prend quelques secondes, pendant
 * lesquelles la liaison ne fait pas d'échange ; le modem attend notre « FILE GO » une minute. */
static void begin(uint32_t size)
{
    up.active = false;
    up.reboot_at = 0;
    SET(error, "");
    /* Une image de la radio fait toujours un nombre entier de mots ; la flash externe, deux puces en
     * parallèle, ne s'écrit que par nombres pairs d'octets */
    if (size < FW_INFO_OFFSET + sizeof(fw_info_t) || size > FW_APP_MAX || size % 4) {
        reply("FILE ERR taille");
        return;
    }
    LOG("maj", "mise à jour de %lu octets : effacement de la zone d'attente", (unsigned long)size);
    up.preparing = true;
    bool ok = qspi_open();
    if (ok) {
        adopt();    /* encore à l'essai : elle sait recevoir une mise à jour, c'est ce qu'on lui demande */
        /* L'en-tête de la mise à jour précédente reste jusqu'à ce que celle-ci soit vérifiée : le
         * chargeur se sert encore de son état (adoptée, refusée), plus de son image. Seule une image
         * qu'il croirait encore à installer doit être oubliée tout de suite. */
        fwstage_hdr_t h;
        if (header_read(FWSTAGE_HDR_ADDR, &h) && h.state != FWSTAGE_DONE)
            ok = erase(FWSTAGE_HDR_ADDR, BSP_QSPI_ERASE_8K);
        ok = ok && erase_image(FWSTAGE_IMG_ADDR, size);
    }
    if (ok) {
        LOCK();
        up.size = size;
        up.got = 0;
        UNLOCK();
        up.crc_rx = 0;
        up.last_pct = 0;
        up.last_data = xTaskGetTickCount();
        up.active = true;
    }
    up.preparing = false;
    reply(ok ? "FILE GO" : "FILE ERR flash externe");
}

/* « FILE END <crc32> » : relit l'image et la vérifie, sauvegarde la version en place, puis écrit
 * l'en-tête qui rend l'image installable. Le modem attend le verdict une minute. */
static void end(uint32_t crc_sent)
{
    if (!up.active)
        return;
    up.saving = true;
    up.active = false;
    const char *err = NULL;
    uint32_t crc = 0;
    static uint8_t first[FW_INFO_OFFSET + sizeof(fw_info_t)] __attribute__((aligned(32)));
    if (up.got != up.size) {
        err = "FILE ERR incomplet";
    } else if (!flash_crc(FWSTAGE_IMG_ADDR, up.size, &crc) ||
               BSP_QSPI_Read(0, first, FWSTAGE_IMG_ADDR, sizeof first) != BSP_ERROR_NONE) {
        err = "FILE ERR flash externe";
    } else if (crc != crc_sent) {
        /* reçu ≠ annoncé : le transfert a abîmé des octets ; relu ≠ reçu : la flash externe */
        LOG("maj", "CRC annoncé %08lx, reçu %08lx, relu en flash %08lx, début relu %02x %02x %02x %02x %02x %02x %02x %02x",
            (unsigned long)crc_sent, (unsigned long)up.crc_rx, (unsigned long)crc, first[0], first[1], first[2],
            first[3], first[4], first[5], first[6], first[7]);
        err = up.crc_rx == crc_sent ? "FILE ERR flash externe" : "FILE ERR crc";
    } else if (!fw_image_plausible(first)) {
        err = "FILE ERR pas un micrologiciel radio";
    } else if (!backup_running()) {
        err = "FILE ERR sauvegarde impossible";
    } else if (!erase(FWSTAGE_HDR_ADDR, BSP_QSPI_ERASE_8K) || !header_write(FWSTAGE_HDR_ADDR, up.size, crc)) {
        /* le champ state reste à l'état effacé : « à installer » */
        err = "FILE ERR flash externe";
    } else {
        const fw_info_t *info = (const fw_info_t *)(first + FW_INFO_OFFSET);
        LOG("maj", "image vérifiée : version %.20s du %.24s ; redémarrage et installation", info->version, info->built);
        up.reboot_at = xTaskGetTickCount() + pdMS_TO_TICKS(1500);
    }
    up.saving = false;
    reply(err ? err : "FILE OK");
}

bool fwupdate_message(const char *msg)
{
    if (strncmp(msg, "FILE ", 5)) {
        mode_event(msg);
        return false;
    }
    if (!strncmp(msg, "FILE BEGIN ", 11)) {
        begin((uint32_t)strtoul(msg + 11, NULL, 10));
    } else if (!strncmp(msg, "FILE END ", 9)) {
        end((uint32_t)strtoul(msg + 9, NULL, 16));
    } else if (!strcmp(msg, "FILE ABORT")) {
        if (up.active)
            LOG("maj", "transfert abandonné par le modem à %lu octets", (unsigned long)up.got);
        if (up.active)
            SET(error, "envoi interrompu");
        up.active = false;
        SET(last, "abandonné");
    }
    return true;
}

bool fwupdate_active(void)
{
    return up.active;
}

uint32_t fwupdate_offset(void)
{
    return up.got;
}

void fwupdate_data(uint32_t offset, const uint8_t *data, uint32_t n)
{
    if (!up.active || offset != up.got)
        return;
    if (n > up.size - up.got)
        n = up.size - up.got;   /* le dernier paquet est complété jusqu'à un multiple de 4 octets */
    if (!n)
        return;
    if (BSP_QSPI_Write(0, (uint8_t *)data, FWSTAGE_IMG_ADDR + up.got, n) != BSP_ERROR_NONE) {
        up.active = false;
        reply("FILE ERR flash externe");
        return;
    }
    up.crc_rx = bl_crc32(up.crc_rx, data, n);
    up.got += n;
    up.last_data = xTaskGetTickCount();
    uint32_t pct = (uint32_t)((uint64_t)up.got * 100u / up.size);
    if (pct >= up.last_pct + 10) {
        up.last_pct = pct - pct % 10;
        LOG("maj", "reçu %lu %%", (unsigned long)up.last_pct);
    }
}

void fwupdate_poll(bool link_up)
{
    TickType_t now = xTaskGetTickCount();
    up.last_poll = now;
    if (up.trial)
        trial_poll(link_up);
    if (!link_up)
        up.served = false;      /* le modem redémarre : il réannoncera sa page */
    /* Le modem a disparu en cours de route (redémarrage, envoi interrompu), ou n'envoie pas la fin :
     * ne pas rester en transfert pour toujours. Aucun en-tête n'annonce cette image : rien ne sera
     * installé. */
    if (up.active && now - up.last_data > pdMS_TO_TICKS(STALL_MS)) {
        up.active = false;
        LOG("maj", "transfert abandonné : plus rien reçu depuis %d s, à %lu octets", STALL_MS / 1000,
            (unsigned long)up.got);
        SET(last, "abandonné (délai)");
        SET(error, "transfert interrompu");
    }
    if (up.active)
        up.mode_since = now;
    if (key[0] && !up.reboot_at && now - up.mode_since > pdMS_TO_TICKS(MODE_IDLE_MS)) {
        LOG("maj", "pas de fichier depuis %d min", MODE_IDLE_MS / 60000);
        fwupdate_mode(false);
    }
    if (up.reboot_at && !up.defer && (int32_t)(now - up.reboot_at) >= 0) {
        LOG("maj", "redémarrage");
        vTaskDelay(pdMS_TO_TICKS(50));
        NVIC_SystemReset();
    }
}

/* Essai de la flash externe, loin de la zone d'attente : effacement, écriture d'un motif à
 * cheval sur plusieurs pages, relecture. Appelé par la console (tâche principale), radio au repos. */
void fwupdate_flash_test(void)
{
    static uint8_t w[1500] __attribute__((aligned(32))), r[1500] __attribute__((aligned(32)));
    const uint32_t addr = 0x800000u + 0x1F0;   /* pas au début d'une page */
    uint8_t id[6] = {0};
    if (!qspi_open()) {
        printf("flash externe : initialisation impossible\n");
        return;
    }
    BSP_QSPI_ReadID(0, id);
    for (unsigned i = 0; i < sizeof w; i++)
        w[i] = (uint8_t)(i * 7u + (i >> 8) + 3u);
    bool e = erase(0x800000u, BSP_QSPI_ERASE_128K);
    memset(r, 0, sizeof r);
    bool blank = BSP_QSPI_Read(0, r, addr, sizeof r) == BSP_ERROR_NONE;
    unsigned not_ff = 0;
    for (unsigned i = 0; i < sizeof r; i++)
        not_ff += r[i] != 0xFF;
    bool wr = BSP_QSPI_Write(0, w, addr, sizeof w) == BSP_ERROR_NONE;
    bool rd = BSP_QSPI_Read(0, r, addr, sizeof r) == BSP_ERROR_NONE;
    unsigned bad = 0, first_bad = 0;
    for (unsigned i = 0; i < sizeof r; i++)
        if (r[i] != w[i] && !bad++)
            first_bad = i;
    /* Une relecture décalée de quelques octets trahit un mauvais nombre de cycles d'attente */
    for (unsigned sh = 1; bad && sh <= 4; sh++) {
        unsigned b2 = 0;
        for (unsigned i = 0; i + sh < sizeof r; i++)
            b2 += r[i + sh] != w[i];
        if (!b2)
            printf("flash externe : la relecture est décalée de %u octets (cycles d'attente de lecture)\n", sh);
    }
    printf("flash externe : identifiant %02x %02x %02x %02x %02x %02x, effacement %s (%u octets non vierges), "
           "écriture %s, relecture %s, %u octets faux sur %u (premier à %u : écrit %02x, relu %02x)\n",
           id[0], id[1], id[2], id[3], id[4], id[5], e && blank ? "ok" : "ERREUR", not_ff, wr ? "ok" : "ERREUR",
           rd ? "ok" : "ERREUR", bad, (unsigned)sizeof r, first_bad, w[first_bad], r[first_bad]);
}

void fwupdate_status(char *buf, uint32_t size)
{
    int n = up.active ? snprintf(buf, size, "transfert en cours, %lu / %lu octets", (unsigned long)up.got,
                                 (unsigned long)up.size)
                      : snprintf(buf, size, "%s", up.last[0] ? up.last : "aucune");
    if (n < 0 || (uint32_t)n >= size)
        return;
    snprintf(buf + n, size - (uint32_t)n, "\n%s  |  retour en arrière : %s",
             up.trial ? "version à l'essai"
             : up.result == FWUP_REFUSED ? "dernière mise à jour refusée, version précédente remise"
             : up.result == FWUP_INSTALLED ? "dernière mise à jour adoptée"
                                           : "aucune mise à jour sans fil installée",
             boot_can_revert() ? "oui" : "non, chargeur ancien (scripts/flash/flash.sh --boot)");
}
