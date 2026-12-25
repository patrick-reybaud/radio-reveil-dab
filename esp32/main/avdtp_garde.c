#include "avdtp_garde.h"

#include "btstack.h"
#include "classic/avdtp_util.h"

/* Garde posée devant l'accepteur AVDTP de BTstack (avdtp_acceptor.c, version 8084741).
 *
 * Le poste a deux points de flux : un récepteur, que prend le téléphone, et une source, pour
 * l'enceinte. BTstack range dans chaque point la liaison qui l'occupe, et suppose ensuite que toute
 * demande qui vise ce point vient d'elle. Avec deux appareils reliés, ce n'est plus vrai : une
 * enceinte qui interroge tous nos points en arrivant, ou qui cherche en nous sa jumelle (paire
 * stéréo), vise le récepteur que le téléphone occupe. Sans cette garde :
 *
 *   - la réponse à sa demande de capacités part vers le téléphone, avec le numéro de la dernière
 *     demande du téléphone ; l'enceinte attend, puis raccroche ;
 *   - sa demande de configuration est refusée (« déjà pris »), mais après que le point a été
 *     remis à zéro et rattaché à elle : quand elle s'en va, BTstack coupe le son du téléphone ;
 *   - ses demandes d'ouverture, de démarrage, de pause ou d'arrêt agissent sur le flux du téléphone.
 *
 * Les deux fonctions de l'accepteur sont détournées à l'édition de liens (option --wrap, dans
 * CMakeLists.txt) : rien n'est modifié dans BTstack, rangée hors du dépôt. Essai sur Mac, avec le
 * vrai accepteur : make -C tests/btduo (scénarios « curieuse » et « jumelle »). */

void __real_avdtp_acceptor_stream_config_subsm(avdtp_connection_t *connection, uint8_t *packet, uint16_t size, int offset);
void __real_avdtp_acceptor_stream_config_subsm_run(avdtp_connection_t *connection);
void __wrap_avdtp_acceptor_stream_config_subsm(avdtp_connection_t *connection, uint8_t *packet, uint16_t size, int offset);
void __wrap_avdtp_acceptor_stream_config_subsm_run(avdtp_connection_t *connection);

static unsigned count;

unsigned avdtp_garde_count(void)
{
    return count;
}

/* Le point de flux `seid` est-il occupé par une autre liaison que `connection` ? */
static avdtp_stream_endpoint_t *taken_by_other(const avdtp_connection_t *connection, uint8_t seid)
{
    avdtp_stream_endpoint_t *ep = avdtp_get_stream_endpoint_for_seid(seid);
    return ep && ep->connection && ep->connection != connection ? ep : NULL;
}

/* Une demande arrive. Celles qui visent le point d'un autre sont refusées ici, sans toucher au
 * point ; seule la lecture de ses capacités, qui ne change rien, est laissée à BTstack. */
void __wrap_avdtp_acceptor_stream_config_subsm(avdtp_connection_t *connection, uint8_t *packet, uint16_t size, int offset)
{
    const avdtp_signaling_packet_t *sig = &connection->acceptor_signaling_packet;
    avdtp_signal_identifier_t si = sig->signal_identifier;
    /* (une demande en plusieurs morceaux n'a son numéro de point que dans le premier : elles sont
     * laissées à BTstack, aucune des demandes refusées ici n'est si longue) */
    if (si != AVDTP_SI_DISCOVER && sig->packet_type == AVDTP_SINGLE_PACKET && offset >= 0 && offset < (int)size) {
        uint8_t seid = packet[offset] >> 2;
        if (taken_by_other(connection, seid)) {
            count++;
            if (si != AVDTP_SI_GET_CAPABILITIES && si != AVDTP_SI_GET_ALL_CAPABILITIES) {
                if (si == AVDTP_SI_ABORT)
                    return;     /* AVDTP : un arrêt d'urgence qui ne vise rien de valide reste sans réponse */
                connection->acceptor_transaction_label = sig->transaction_label;
                connection->acceptor_local_seid = seid;
                connection->reject_signal_identifier = si;
                connection->reject_service_category = 0;
                connection->error_code = AVDTP_ERROR_CODE_BAD_STATE;
                connection->acceptor_connection_state = AVDTP_SIGNALING_CONNECTION_ACCEPTOR_W2_REJECT_WITH_ERROR_CODE;
                if (si == AVDTP_SI_SET_CONFIGURATION || si == AVDTP_SI_RECONFIGURE) {
                    connection->error_code = AVDTP_ERROR_CODE_SEP_IN_USE;
                    connection->acceptor_connection_state = AVDTP_SIGNALING_CONNECTION_ACCEPTOR_W2_REJECT_CATEGORY_WITH_ERROR_CODE;
                } else if (si == AVDTP_SI_START || si == AVDTP_SI_SUSPEND) {
                    connection->acceptor_connection_state = AVDTP_SIGNALING_CONNECTION_ACCEPTOR_W2_REJECT_ACP_SEID_WITH_ERROR_CODE;
                }
                avdtp_request_can_send_now_acceptor(connection);
                return;
            }
        }
    }
    __real_avdtp_acceptor_stream_config_subsm(connection, packet, size, offset);
}

/* Une réponse part. BTstack l'adresse à la liaison rangée dans le point visé : le temps de
 * l'envoi, c'est celle du demandeur. Seule une lecture de capacités arrive jusqu'ici pour le point
 * d'un autre ; elle a trouvé le point au repos (BTstack ignore sinon la demande), et il y revient
 * avec cet envoi : l'occupant ne voit rien. */
void __wrap_avdtp_acceptor_stream_config_subsm_run(avdtp_connection_t *connection)
{
    avdtp_stream_endpoint_t *ep = taken_by_other(connection, connection->acceptor_local_seid);
    avdtp_connection_t *owner = ep ? ep->connection : NULL;
    if (ep)
        ep->connection = connection;
    __real_avdtp_acceptor_stream_config_subsm_run(connection);
    if (ep)
        ep->connection = owner;
}
