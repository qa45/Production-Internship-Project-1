#ifndef PROJECT_MENU_H
#define PROJECT_MENU_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint32_t sample_interval_ms;
    uint8_t sample_count;
    uint8_t sensor_type;
} project_menu_config_t;

typedef struct
{
    bool active;
    project_menu_config_t pending;
} project_menu_t;

enum
{
    PROJECT_MENU_EVENT_NONE    = 0x00U,
    PROJECT_MENU_EVENT_REFRESH = 0x01U,
    PROJECT_MENU_EVENT_APPLY   = 0x02U,
    PROJECT_MENU_EVENT_CLOSE   = 0x04U
};

void ProjectMenu_Init(project_menu_t *menu);
bool ProjectMenu_IsActive(const project_menu_t *menu);
bool ProjectMenu_ShouldOpen(uint16_t x, uint16_t y);
void ProjectMenu_Open(project_menu_t *menu, const project_menu_config_t *current);
uint8_t ProjectMenu_HandleTouch(project_menu_t *menu, uint16_t x, uint16_t y);
void ProjectMenu_Draw(const project_menu_t *menu);
void ProjectMenu_GetPendingConfig(const project_menu_t *menu, project_menu_config_t *out_config);
void ProjectMenu_Close(project_menu_t *menu);

#endif /* PROJECT_MENU_H */

