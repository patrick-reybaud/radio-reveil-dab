/* Configuration de BTstack pour le modem du radio-réveil.
 *
 * Bluetooth classique : A2DP récepteur (téléphone) et émetteur (enceinte),
 * AVRCP contrôleur (titre du morceau, commandes du lecteur). Contrôleur interne de l'ESP32,
 * relié par le VHCI. Tiré de port/esp32 de BTstack, allégé. */
#ifndef BTSTACK_CONFIG_H
#define BTSTACK_CONFIG_H

#include "sdkconfig.h"

/* Portage ESP32 */
#define HAVE_ASSERT
#define HAVE_EMBEDDED_TIME_MS
#define HAVE_FREERTOS_INCLUDE_PREFIX
#define HAVE_FREERTOS_TASK_NOTIFICATIONS
#define HAVE_MALLOC

/* Contrôle de flux du contrôleur vers la pile : exigé par le VHCI */
#define ENABLE_HCI_CONTROLLER_TO_HOST_FLOW_CONTROL

#define ENABLE_CLASSIC

/* Le composant BTstack de l'ESP32 compile aussi ses sources BLE, qui exigent ENABLE_BLE. Elles
 * restent inertes : le modem n'appelle aucune fonction BLE. */
#define ENABLE_BLE
/* réglages du portage ESP32 de BTstack, repris tels quels pour que tout compile (BLE, maillage) */
#include "esp_idf_version.h"
#define ENABLE_ATT_DELAYED_RESPONSE
#define ENABLE_L2CAP_LE_CREDIT_BASED_FLOW_CONTROL_MODE
#define ENABLE_LE_CENTRAL
#define ENABLE_LE_DATA_LENGTH_EXTENSION
#define ENABLE_LE_PERIPHERAL
#define ENABLE_LE_SECURE_CONNECTIONS
#if (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 4, 2)) && defined(CONFIG_BT_SMP_CRYPTO_STACK_TINYCRYPT)
#define HAVE_ESP_IDF_TINYCRYPT_ECC_P256
#else
#define ENABLE_MICRO_ECC_FOR_LE_SECURE_CONNECTIONS
#endif
#define NVM_NUM_DEVICE_DB_ENTRIES 4
#define ENABLE_MESH
#define ENABLE_MESH_ADV_BEARER
#define ENABLE_MESH_GATT_BEARER
#define ENABLE_MESH_PB_ADV
#define ENABLE_MESH_PB_GATT
#define ENABLE_MESH_PROVISIONER
#define ENABLE_MESH_PROXY_SERVER
#define MAX_NR_MESH_SUBNETS 2
#define MAX_NR_MESH_TRANSPORT_KEYS 16
#define MAX_NR_MESH_VIRTUAL_ADDRESSES 16
#define MAX_NR_MESH_NETWORK_KEYS (MAX_NR_MESH_SUBNETS + 1)

/* Erreurs seulement. Les traces d'information de BTstack passent par la console série, qui
 * bloque la pile à chaque ligne : elles faisaient hoqueter le son pendant l'essai. */
#define ENABLE_LOG_ERROR
#define ENABLE_PRINTF_HEXDUMP   /* exigé par la sortie des traces sur la console */

/* Clés d'appairage gardées en NVS (espace « BTstack ») */
#define NVM_NUM_LINK_KEYS 16

/* Tampons */
#define HCI_ACL_PAYLOAD_SIZE (1691 + 4)
#define HCI_HOST_ACL_PACKET_LEN 1024
#define HCI_HOST_ACL_PACKET_NUM 20
#define HCI_HOST_SCO_PACKET_LEN 60
#define HCI_HOST_SCO_PACKET_NUM 10

#endif
