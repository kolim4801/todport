#ifndef TOD_SIM_SERVICES_H
#define TOD_SIM_SERVICES_H
#include <stdbool.h>
#include <stdint.h>
typedef struct tod_game tod_game;
typedef struct tod_game_hero tod_game_hero;
enum { TOD_GAME_RESERVES = 3, TOD_GAME_ROSTER_MAX = 7 };
typedef enum tod_service_op {
    TOD_SVC_NONE = 0, TOD_SVC_SWAP_RESERVE, TOD_SVC_REVIVE_HERO,
    TOD_SVC_SMITH_REPAIR_ALL, TOD_SVC_SMITH_FORGE_SWORD, TOD_SVC_SMITH_FORGE_BOW,
    TOD_SVC_SMITH_FORGE_ARMOR, TOD_SVC_SMITH_CUSTOMIZE, TOD_SVC_SMITH_SELL,
    TOD_SVC_PRIEST_HEAL_PARTY, TOD_SVC_PRIEST_BUY_HP, TOD_SVC_PRIEST_BUY_KI,
    TOD_SVC_PRIEST_OFFERING, TOD_SVC_PRIEST_BUY_ANTIDOTE,
    TOD_SVC_PRIEST_BUY_RESTORATIVE, TOD_SVC_SMITH_SOCKET
} tod_service_op;
void tod_services_init_reserves(tod_game *g);
int32_t tod_services_repair_cost(const tod_game *g);
int32_t tod_services_forge_cost(const tod_game *g);
int32_t tod_services_revive_cost(const tod_game_hero *h);
bool tod_services_can_access(const tod_game *g, uint8_t op);
bool tod_services_exec(tod_game *g, uint8_t op, uint8_t arg0, uint8_t arg1);
#endif
