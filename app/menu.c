#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "ST7789v.h"
#include "my_project_mode.h"

#define MENU_BG_COLOR       BLACK
#define MENU_TEXT_COLOR     WHITE
#define MENU_HIGHLIGHT_COLOR BLUE
#define MENU_ACTION_COLOR   GREEN
#define MENU_CANCEL_COLOR   RED

#define MENU_OPEN_Y_MIN     (280U)

#define MENU_INTERVAL_STEP_MS   (1000U)
#define MENU_INTERVAL_MIN_MS    (1000U)
#define MENU_INTERVAL_MAX_MS    (60000U)

#define MENU_SAMPLE_MIN_COUNT   (3U)
#define MENU_SAMPLE_MAX_COUNT   (100U)

typedef struct
{
    uint16_t x1;
    uint16_t y1;
    uint16_t x2;
    uint16_t y2;
} menu_button_t;

static const menu_button_t kIntervalMinusBtn = { 10U,  60U,  60U, 100U };
static const menu_button_t kIntervalPlusBtn  = { 180U, 60U, 230U, 100U };
static const menu_button_t kSampleMinusBtn   = { 10U, 120U,  60U, 160U };
static const menu_button_t kSamplePlusBtn    = { 180U,120U, 230U, 160U };
static const menu_button_t kSensorPrevBtn    = { 10U, 180U,  60U, 220U };
static const menu_button_t kSensorNextBtn    = { 180U,180U, 230U, 220U };
static const menu_button_t kSaveBtn          = { 10U, 250U, 110U, 300U };
static const menu_button_t kCancelBtn        = { 130U,250U, 230U, 300U };

static bool menu_point_in_button(uint16_t x, uint16_t y, const menu_button_t *btn);
static void menu_draw_button(const menu_button_t *btn, uint16_t color, const char *label);
static const char *menu_sensor_name(uint8_t sensor_type);

void ProjectMenu_Init(project_menu_t *menu)
{
    if (menu == NULL)
    {
        return;
    }

    menu->active = false;
    menu->pending.sample_interval_ms = MENU_INTERVAL_MIN_MS * 3U;
    menu->pending.sample_count = 10U;
    menu->pending.sensor_type = MY_PROJECT_SENSOR_TEMPERATURE;
}

bool ProjectMenu_IsActive(const project_menu_t *menu)
{
    return (menu != NULL) && menu->active;
}

bool ProjectMenu_ShouldOpen(uint16_t x, uint16_t y)
{
    (void)x;
    return (y >= MENU_OPEN_Y_MIN);
}

void ProjectMenu_Open(project_menu_t *menu, const project_menu_config_t *current)
{
    if (menu == NULL || current == NULL)
    {
        return;
    }

    menu->active = true;
    menu->pending = *current;
}

uint8_t ProjectMenu_HandleTouch(project_menu_t *menu, uint16_t x, uint16_t y)
{
    if (menu == NULL || !menu->active)
    {
        return PROJECT_MENU_EVENT_NONE;
    }

    uint8_t events = PROJECT_MENU_EVENT_NONE;

    if (menu_point_in_button(x, y, &kIntervalMinusBtn))
    {
        if (menu->pending.sample_interval_ms > MENU_INTERVAL_MIN_MS)
        {
            menu->pending.sample_interval_ms -= MENU_INTERVAL_STEP_MS;
            if (menu->pending.sample_interval_ms < MENU_INTERVAL_MIN_MS)
            {
                menu->pending.sample_interval_ms = MENU_INTERVAL_MIN_MS;
            }
            events |= PROJECT_MENU_EVENT_REFRESH;
        }
    }
    else if (menu_point_in_button(x, y, &kIntervalPlusBtn))
    {
        if (menu->pending.sample_interval_ms < MENU_INTERVAL_MAX_MS)
        {
            menu->pending.sample_interval_ms += MENU_INTERVAL_STEP_MS;
            if (menu->pending.sample_interval_ms > MENU_INTERVAL_MAX_MS)
            {
                menu->pending.sample_interval_ms = MENU_INTERVAL_MAX_MS;
            }
            events |= PROJECT_MENU_EVENT_REFRESH;
        }
    }
    else if (menu_point_in_button(x, y, &kSampleMinusBtn))
    {
        if (menu->pending.sample_count > MENU_SAMPLE_MIN_COUNT)
        {
            menu->pending.sample_count--;
            events |= PROJECT_MENU_EVENT_REFRESH;
        }
    }
    else if (menu_point_in_button(x, y, &kSamplePlusBtn))
    {
        if (menu->pending.sample_count < MENU_SAMPLE_MAX_COUNT)
        {
            menu->pending.sample_count++;
            events |= PROJECT_MENU_EVENT_REFRESH;
        }
    }
    else if (menu_point_in_button(x, y, &kSensorPrevBtn))
    {
        if (menu->pending.sensor_type <= MY_PROJECT_SENSOR_LIGHT)
        {
            menu->pending.sensor_type = MY_PROJECT_SENSOR_HUMIDITY;
        }
        else
        {
            menu->pending.sensor_type--;
        }
        events |= PROJECT_MENU_EVENT_REFRESH;
    }
    else if (menu_point_in_button(x, y, &kSensorNextBtn))
    {
        if (menu->pending.sensor_type >= MY_PROJECT_SENSOR_HUMIDITY)
        {
            menu->pending.sensor_type = MY_PROJECT_SENSOR_LIGHT;
        }
        else
        {
            menu->pending.sensor_type++;
        }
        events |= PROJECT_MENU_EVENT_REFRESH;
    }
    else if (menu_point_in_button(x, y, &kSaveBtn))
    {
        events |= (PROJECT_MENU_EVENT_APPLY | PROJECT_MENU_EVENT_CLOSE);
    }
    else if (menu_point_in_button(x, y, &kCancelBtn))
    {
        events |= PROJECT_MENU_EVENT_CLOSE;
    }

    return events;
}

void ProjectMenu_Draw(const project_menu_t *menu)
{
    if (menu == NULL || !menu->active)
    {
        return;
    }

    char line[48];

    LCD_Clear(MENU_BG_COLOR);

    LCD_ShowString(20U, 20U, (const uint8_t *)"Project Menu", MENU_HIGHLIGHT_COLOR);

    menu_draw_button(&kIntervalMinusBtn, MENU_HIGHLIGHT_COLOR, "-");
    menu_draw_button(&kIntervalPlusBtn, MENU_HIGHLIGHT_COLOR, "+");
    (void)snprintf(line, sizeof(line), "Interval: %lu ms", (unsigned long)menu->pending.sample_interval_ms);
    LCD_ShowString(70U, 70U, (const uint8_t *)line, MENU_TEXT_COLOR);

    menu_draw_button(&kSampleMinusBtn, MENU_HIGHLIGHT_COLOR, "-");
    menu_draw_button(&kSamplePlusBtn, MENU_HIGHLIGHT_COLOR, "+");
    (void)snprintf(line, sizeof(line), "Samples : %u", (unsigned int)menu->pending.sample_count);
    LCD_ShowString(70U, 130U, (const uint8_t *)line, MENU_TEXT_COLOR);

    menu_draw_button(&kSensorPrevBtn, MENU_HIGHLIGHT_COLOR, "<");
    menu_draw_button(&kSensorNextBtn, MENU_HIGHLIGHT_COLOR, ">");
    (void)snprintf(line, sizeof(line), "Sensor  : %s", menu_sensor_name(menu->pending.sensor_type));
    LCD_ShowString(70U, 190U, (const uint8_t *)line, MENU_TEXT_COLOR);

    menu_draw_button(&kSaveBtn, MENU_ACTION_COLOR, "Save");
    menu_draw_button(&kCancelBtn, MENU_CANCEL_COLOR, "Cancel");

    LCD_ShowString(20U, 310U - 16U, (const uint8_t *)"Tap Save to apply, Cancel to exit", MENU_TEXT_COLOR);
}

void ProjectMenu_GetPendingConfig(const project_menu_t *menu, project_menu_config_t *out_config)
{
    if (menu == NULL || out_config == NULL)
    {
        return;
    }

    *out_config = menu->pending;
}

void ProjectMenu_Close(project_menu_t *menu)
{
    if (menu == NULL)
    {
        return;
    }

    menu->active = false;
}

static bool menu_point_in_button(uint16_t x, uint16_t y, const menu_button_t *btn)
{
    return (x >= btn->x1) && (x <= btn->x2) && (y >= btn->y1) && (y <= btn->y2);
}

static void menu_draw_button(const menu_button_t *btn, uint16_t color, const char *label)
{
    LCD_Fill(btn->x1, btn->y1, btn->x2, btn->y2, color);
    if (label != NULL)
    {
        uint16_t box_width = (uint16_t)(btn->x2 - btn->x1);
        uint16_t box_height = (uint16_t)(btn->y2 - btn->y1);
        uint16_t label_width = (uint16_t)(strlen(label) * 8U);
        uint16_t label_height = 16U;

        uint16_t text_x = btn->x1;
        uint16_t text_y = btn->y1;

        if (box_width > label_width)
        {
            text_x += (uint16_t)((box_width - label_width) / 2U);
        }
        if (box_height > label_height)
        {
            text_y += (uint16_t)((box_height - label_height) / 2U);
        }

        LCD_ShowString(text_x, text_y, (const uint8_t *)label, MENU_TEXT_COLOR);
    }
}

static const char *menu_sensor_name(uint8_t sensor_type)
{
    switch (sensor_type)
    {
    case MY_PROJECT_SENSOR_LIGHT:
        return "Light (lux)";
    case MY_PROJECT_SENSOR_PRESSURE:
        return "Pressure (Pa)";
    case MY_PROJECT_SENSOR_TEMPERATURE:
        return "Temp (degC)";
    case MY_PROJECT_SENSOR_HUMIDITY:
        return "Humidity (%)";
    default:
        return "Unknown";
    }
}
