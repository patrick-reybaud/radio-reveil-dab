#include "https.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "mbedtls/ecp.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "memoire.h"
#include "net.h"
#include "nvs.h"

static const char *TAG = "https";

#define NVS_SPACE "https"
#define TLS_FIRST_BYTE 0x16          /* « handshake » : aucune demande HTTP ne commence ainsi */
#define HANDSHAKE_MS 6000            /* le serveur ne traite qu'une demande à la fois : un client muet ne le tient pas longtemps */
/* Chrome ouvre d'avance des connexions, et mène pour elles l'échange jusqu'au bout : la demande vient plus
 * tard, ou jamais. Passé ce délai, la connexion est refermée sans un mot, et le navigateur en ouvre une autre. */
#define FIRST_REQUEST_MS 2000
#define READ_MS 10000                /* ensuite : comme recv_wait_timeout, pour les dépôts de fichiers */
#define KEY_MAX 200
#define CERT_MAX 1024

static int rng(void *ctx, unsigned char *out, size_t n)
{
    esp_fill_random(out, n);         /* Wi-Fi allumé : c'est alors un vrai générateur de hasard */
    return 0;
}

/* ---------------------------------------------------------------- certificat */

/* Ce que le poste présente : une clé, un certificat à son adresse. Compté, parce que l'adresse peut
 * changer pendant que d'anciennes connexions ne sont pas encore refermées. Tout se passe dans la tâche
 * du serveur : pas de verrou. */
typedef struct {
    int refs;
    char ip[16];
    mbedtls_pk_context key;
    mbedtls_x509_crt cert;
    mbedtls_ssl_config conf;
} ident_t;

static ident_t *current;

static void ident_drop(ident_t *id)
{
    if (!id || --id->refs)
        return;
    mbedtls_ssl_config_free(&id->conf);
    mbedtls_x509_crt_free(&id->cert);
    mbedtls_pk_free(&id->key);
    free(id);
}

/* Écrit un certificat pour l'adresse `ip`, signé par sa propre clé. Retourne sa longueur, placée au
 * début de `out`, ou une valeur négative. */
static int cert_write(mbedtls_pk_context *key, const char *ip, uint8_t *out, size_t size)
{
    static const char NAME[] = "CN=Tuner 1975,O=Radio-reveil";
    uint32_t addr = inet_addr(ip);                      /* déjà dans l'ordre du réseau */
    uint8_t serial[16];
    rng(NULL, serial, sizeof serial);
    serial[0] = (serial[0] & 0x7F) | 0x40;              /* positif, et de longueur fixe */
    mbedtls_x509_san_list san = {
        .node = {.type = MBEDTLS_X509_SAN_IP_ADDRESS, .san.unstructured_name = {.p = (uint8_t *)&addr, .len = 4}},
    };
    mbedtls_asn1_sequence usage = {
        .buf = {.tag = MBEDTLS_ASN1_OID, .len = MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH), .p = (uint8_t *)MBEDTLS_OID_SERVER_AUTH},
    };
    mbedtls_x509write_cert w;
    mbedtls_x509write_crt_init(&w);
    mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&w, key);
    mbedtls_x509write_crt_set_issuer_key(&w, key);
    int r = mbedtls_x509write_crt_set_serial_raw(&w, serial, sizeof serial);
    if (!r)
        r = mbedtls_x509write_crt_set_subject_name(&w, NAME);
    if (!r)
        r = mbedtls_x509write_crt_set_issuer_name(&w, NAME);
    /* dates fixes : le module ne sait pas toujours l'heure quand il le fabrique */
    if (!r)
        r = mbedtls_x509write_crt_set_validity(&w, "20260101000000", "20491231235959");
    if (!r)
        r = mbedtls_x509write_crt_set_basic_constraints(&w, 0, -1);
    if (!r)
        r = mbedtls_x509write_crt_set_key_usage(&w, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
    if (!r)
        r = mbedtls_x509write_crt_set_ext_key_usage(&w, &usage);
    if (!r)
        r = mbedtls_x509write_crt_set_subject_alternative_name(&w, &san);
    if (!r)
        r = mbedtls_x509write_crt_der(&w, out, size, rng, NULL);     /* écrit à la fin du tampon */
    if (r > 0)
        memmove(out, out + size - r, (size_t)r);
    mbedtls_x509write_crt_free(&w);
    return r;
}

/* La clé et le certificat gardés, s'ils sont bons pour cette adresse ; sinon de nouveaux. L'adresse
 * change : même clé, nouveau certificat. */
static int ident_fill(ident_t *id, uint8_t *der)
{
    char ip[sizeof id->ip] = "";
    size_t n = KEY_MAX, m = sizeof ip;
    nvs_handle_t h = 0;
    bool store = nvs_open(NVS_SPACE, NVS_READWRITE, &h) == ESP_OK;
    int r = -1;
    if (store && nvs_get_blob(h, "cle", der, &n) == ESP_OK)
        r = mbedtls_pk_parse_key(&id->key, der, n, NULL, 0, rng, NULL);
    if (!r) {
        n = CERT_MAX;
        if (nvs_get_str(h, "ip", ip, &m) == ESP_OK && !strcmp(ip, id->ip) && nvs_get_blob(h, "cert", der, &n) == ESP_OK &&
            !mbedtls_x509_crt_parse_der(&id->cert, der, n) && !mbedtls_pk_check_pair(&id->cert.pk, &id->key, rng, NULL)) {
            nvs_close(h);
            return 0;
        }
        mbedtls_x509_crt_free(&id->cert);
        mbedtls_x509_crt_init(&id->cert);
    } else {
        mbedtls_pk_free(&id->key);
        mbedtls_pk_init(&id->key);
        r = mbedtls_pk_setup(&id->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
        if (!r)
            r = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(id->key), rng, NULL);
        int k = r ? r : mbedtls_pk_write_key_der(&id->key, der, KEY_MAX);
        if (k > 0 && store)
            nvs_set_blob(h, "cle", der + KEY_MAX - k, (size_t)k);
        memset(der, 0, KEY_MAX);
    }
    int c = r ? r : cert_write(&id->key, id->ip, der, CERT_MAX);
    r = c > 0 ? mbedtls_x509_crt_parse_der(&id->cert, der, (size_t)c) : c ? c : -1;
    if (!r && store) {
        nvs_set_blob(h, "cert", der, (size_t)c);
        nvs_set_str(h, "ip", id->ip);
        nvs_commit(h);
    }
    if (store)
        nvs_close(h);
    if (!r)
        ESP_LOGI(TAG, "nouveau certificat, pour %s", id->ip);
    return r;
}

/* L'identité pour l'adresse d'aujourd'hui, faite ou relue au besoin */
static ident_t *ident_get(void)
{
    if (current && !strcmp(current->ip, net_ip()))
        return current;
    if (!net_ip()[0])
        return NULL;
    ident_t *id = calloc(1, sizeof *id);
    uint8_t *der = malloc(CERT_MAX);
    if (!id || !der) {
        free(id);
        free(der);
        return NULL;
    }
    id->refs = 1;
    strlcpy(id->ip, net_ip(), sizeof id->ip);
    mbedtls_pk_init(&id->key);
    mbedtls_x509_crt_init(&id->cert);
    mbedtls_ssl_config_init(&id->conf);
    int r = ident_fill(id, der);
    free(der);
    if (!r)
        r = mbedtls_ssl_config_defaults(&id->conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (!r) {
        mbedtls_ssl_conf_rng(&id->conf, rng, NULL);
        r = mbedtls_ssl_conf_own_cert(&id->conf, &id->cert, &id->key);
    }
    if (r) {
        ESP_LOGE(TAG, "pas de HTTPS : -0x%x", (unsigned)-r);
        ident_drop(id);
        return NULL;
    }
    ident_drop(current);
    return current = id;
}

/* ---------------------------------------------------------------- connexions */

typedef struct {
    mbedtls_ssl_context ssl;
    ident_t *id;
    int fd;
} tls_t;

static void set_timeouts(int fd, int ms)
{
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = ms % 1000 * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static bool again(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static int bio_send(void *ctx, const unsigned char *b, size_t n)
{
    int r = send(((tls_t *)ctx)->fd, b, n, 0);
    return r >= 0 ? r : again() ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
}

static int bio_recv(void *ctx, unsigned char *b, size_t n)
{
    int r = recv(((tls_t *)ctx)->fd, b, n, 0);
    return r >= 0 ? r : again() ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
}

static void tls_free(void *ctx)
{
    tls_t *t = ctx;
    mbedtls_ssl_free(&t->ssl);
    ident_drop(t->id);
    free(t);
}

static int tls_recv(httpd_handle_t hd, int fd, char *buf, size_t n, int flags)
{
    tls_t *t = httpd_sess_get_transport_ctx(hd, fd);
    int r = t ? mbedtls_ssl_read(&t->ssl, (unsigned char *)buf, n) : -1;
    if (r >= 0)
        return r;
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
        return HTTPD_SOCK_ERR_TIMEOUT;
    return r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF ? 0 : HTTPD_SOCK_ERR_FAIL;
}

static int tls_send(httpd_handle_t hd, int fd, const char *buf, size_t n, int flags)
{
    tls_t *t = httpd_sess_get_transport_ctx(hd, fd);
    int r = t ? mbedtls_ssl_write(&t->ssl, (const unsigned char *)buf, n) : -1;
    if (r >= 0)
        return r;
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

/* Octets déjà déchiffrés, que select() ne verra pas sur la connexion */
static int tls_pending(httpd_handle_t hd, int fd)
{
    tls_t *t = httpd_sess_get_transport_ctx(hd, fd);
    return t ? (int)mbedtls_ssl_get_bytes_avail(&t->ssl) : 0;
}

static bool tls_open(httpd_handle_t hd, int fd)
{
    ident_t *id = ident_get();
    tls_t *t = id ? calloc(1, sizeof *t) : NULL;
    if (!t)
        return false;
    t->fd = fd;
    t->id = id;
    id->refs++;
    mbedtls_ssl_init(&t->ssl);
    int r = mbedtls_ssl_setup(&t->ssl, &id->conf);
    int64_t t0 = esp_timer_get_time();
    if (!r) {
        mbedtls_ssl_set_bio(&t->ssl, t, bio_send, bio_recv, NULL);
        set_timeouts(fd, HANDSHAKE_MS / 3);
        do
            r = mbedtls_ssl_handshake(&t->ssl);
        while ((r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) &&
               esp_timer_get_time() - t0 < HANDSHAKE_MS * 1000);
    }
    if (r) {
        /* Attendu à la première visite : le navigateur ferme la connexion pour afficher son avertissement */
        ESP_LOGI(TAG, "connexion refermée avant la fin de l'échange (-0x%x)", (unsigned)-r);
        tls_free(t);
        return false;
    }
    /* La première, puis seulement quand la marge de pile baisse : les traces du module tournent en rond,
     * et un navigateur ouvre beaucoup de connexions */
    static unsigned low = UINT_MAX;
    unsigned margin = (unsigned)uxTaskGetStackHighWaterMark(NULL);
    if (margin < low) {
        low = margin;
        ESP_LOGI(TAG, "connexion chiffrée en %d ms (%s), pile du serveur : %u octets de marge",
                 (int)((esp_timer_get_time() - t0) / 1000), mbedtls_ssl_get_ciphersuite(&t->ssl), margin);
    }
    httpd_sess_set_transport_ctx(hd, fd, t, tls_free);
    httpd_sess_set_recv_override(hd, fd, tls_recv);
    httpd_sess_set_send_override(hd, fd, tls_send);
    httpd_sess_set_pending_override(hd, fd, tls_pending);
    return true;
}

static int plain_recv(httpd_handle_t hd, int fd, char *buf, size_t n, int flags)
{
    int r = recv(fd, buf, n, flags);
    return r >= 0 ? r : again() ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

/* Première lecture d'une connexion : en clair, ou chiffrée ? Le serveur ne lit que quand des octets
 * sont là : une connexion ouverte d'avance par le navigateur, et muette, ne bloque rien. */
static int first_recv(httpd_handle_t hd, int fd, char *buf, size_t n, int flags)
{
    uint8_t b;
    int r = recv(fd, &b, 1, MSG_PEEK);
    if (r <= 0)
        return r == 0 ? 0 : again() ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
    if (b == TLS_FIRST_BYTE) {
        if (!tls_open(hd, fd))
            return HTTPD_SOCK_ERR_FAIL;
        set_timeouts(fd, FIRST_REQUEST_MS);
        r = tls_recv(hd, fd, buf, n, flags);
        set_timeouts(fd, READ_MS);
        return r == HTTPD_SOCK_ERR_TIMEOUT ? 0 : r;     /* 0 : refermée, sans la réponse 408 du serveur */
    }
    httpd_sess_set_recv_override(hd, fd, plain_recv);
    return plain_recv(hd, fd, buf, n, flags);
}

static esp_err_t on_open(httpd_handle_t hd, int fd)
{
    return httpd_sess_set_recv_override(hd, fd, first_recv);
}

static void on_close(httpd_handle_t hd, int fd)
{
    tls_t *t = httpd_sess_get_transport_ctx(hd, fd);
    if (t) {
        set_timeouts(fd, 500);
        mbedtls_ssl_close_notify(&t->ssl);     /* avant close() : tls_free() vient après */
    }
    close(fd);
}

void https_prepare(httpd_config_t *cfg)
{
    if (!memoire_ext_ok())
        return;
    cfg->open_fn = on_open;
    cfg->close_fn = on_close;
}
