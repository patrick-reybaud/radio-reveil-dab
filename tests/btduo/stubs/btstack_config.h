/* Configuration de BTstack pour le banc sur Mac (tests/btduo) : les mêmes choix que le module
 * (esp32/components/btstack_config) pour ce qui touche l'A2DP et l'AVDTP, sans le BLE. */
#ifndef BTSTACK_CONFIG_H
#define BTSTACK_CONFIG_H

#define HAVE_ASSERT
#define HAVE_MALLOC
#define ENABLE_CLASSIC
#define ENABLE_LOG_ERROR
#define ENABLE_LOG_INFO
#define ENABLE_PRINTF_HEXDUMP
#define NVM_NUM_LINK_KEYS 16
#define HCI_ACL_PAYLOAD_SIZE (1691 + 4)
#define HCI_HOST_ACL_PACKET_LEN 1024
#define HCI_HOST_ACL_PACKET_NUM 20
#define HCI_HOST_SCO_PACKET_LEN 60
#define HCI_HOST_SCO_PACKET_NUM 10

/* Sur le module, une assertion de BTstack arrête le modem (il redémarre). Ici elle est notée et
 * le scénario s'arrête là. */
void banc_assert(const char *file, int line);
#define btstack_assert(c) do { if (!(c)) banc_assert(__FILE__, __LINE__); } while (0)

#endif
