/* The part of PSNova PC Overhaul's nova_actions.h that its menu code (nova_menu.c) uses, answered by this game's PC
 * keyboard layout (pcmenu.c; window.c pc_down): the actions' names and the menus' confirm and back buttons. */
#ifndef NOVA_ACTIONS_H
#define NOVA_ACTIONS_H
#include <stdint.h>
enum NovaAction {
    NOVA_WEAPON_1, NOVA_WEAPON_2, NOVA_WEAPON_3, NOVA_WEAPON_4,
    NOVA_JUMP, NOVA_DODGE, NOVA_ACCESS, NOVA_AUTORUN, NOVA_LOCK, NOVA_MENU,
    NOVA_MOVE_FORWARD, NOVA_MOVE_LEFT, NOVA_MOVE_BACK, NOVA_MOVE_RIGHT,
    NOVA_VIEW, NOVA_CENTER, NOVA_MAP, NOVA_WHEEL,
    NOVA_INVENTORY, NOVA_EQUIPMENT, NOVA_JOURNAL, NOVA_STATUS,
    NOVA_ACTION_COUNT
};
int nova_action_matches(int action, int scancode);
uint32_t nova_menu_confirm_button(void);
uint32_t nova_menu_back_button(void);
#endif
