/* Le vrai majauto.c, et de quoi repartir d'un démarrage : ses variables sont statiques */
#include "../../firmware/App/bt/majauto.c"

void majauto_test_reset(void)
{
    memset(&in, 0, sizeof in);
    memset(&st, 0, sizeof st);
}
