#include "my_project_mode.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "app.h"
#include "common.h"
#include "hdc1000.h"
#include "lorawan_node_driver.h"
#include "gpio.h"
#include "usart.h"
#include "ST7789v.h"
#include "opt3001.h"
#include "MPL3115.h"
#include "menu.h"
#include "XPT2046.h"
#include "project_flash_store.h"

#define MY_PROJ_DEFAULT_SAMPLE_INTERVAL_MS   (3000U)
#define MY_PROJ_DEFAULT_SAMPLE_COUNT         (10U)
#define MY_PROJ_SAMPLE_BUFFER_SIZE           (100U)
#define MY_PROJ_FRAME_SIZE                   (9U)
#define MY_PROJ_DOWNLINK_CACHE_SIZE          (64U)
#define MY_PROJ_FRAME_HEADER                 (0xAAU)
#define MY_PROJ_FRAME_TAIL                   (0x0FU)
#define SENSOR_TYPE_LIGHT        (MY_PROJECT_SENSOR_LIGHT)
#define SENSOR_TYPE_PRESSURE     (MY_PROJECT_SENSOR_PRESSURE)
#define SENSOR_TYPE_TEMPERATURE  (MY_PROJECT_SENSOR_TEMPERATURE)
#define SENSOR_TYPE_HUMIDITY     (MY_PROJECT_SENSOR_HUMIDITY)

#define LIGHT_THRESHOLD_RAW       (300000UL)
#define PRESSURE_THRESHOLD_RAW    (101000UL)
#define TEMPERATURE_THRESHOLD_RAW (30000UL)
#define HUMIDITY_THRESHOLD_RAW    (60000UL)

#define MY_PROJ_DEFAULT_SENSOR_TYPE   (SENSOR_TYPE_TEMPERATURE)

#define MY_PROJ_LCD_WIDTH             (240U)
#define MY_PROJ_LCD_HEIGHT            (320U)
#define MY_PROJ_LCD_LINE_HEIGHT       (16U)
#define MY_PROJ_LCD_MARGIN_X          (0U)
#define MY_PROJ_LCD_BG_COLOR          BLACK
#define MY_PROJ_LCD_HEADER_COLOR      YELLOW
#define MY_PROJ_LCD_TEXT_COLOR        WHITE
#define MY_PROJ_LCD_OK_COLOR          GREEN
#define MY_PROJ_LCD_WARN_COLOR        RED

#define MY_PROJ_BUTTON_AREA_Y         (280U)
#define MY_PROJ_BUTTON_HEIGHT         (MY_PROJ_LCD_HEIGHT - MY_PROJ_BUTTON_AREA_Y)
#define MY_PROJ_BUTTON_MARGIN_X       (8U)
#define MY_PROJ_BUTTON_WIDTH          (70U)
#define MY_PROJ_BUTTON_GAP            (10U)
#define MY_PROJ_BUTTON_MENU_X0        (MY_PROJ_BUTTON_MARGIN_X)
#define MY_PROJ_BUTTON_MENU_X1        (MY_PROJ_BUTTON_MENU_X0 + MY_PROJ_BUTTON_WIDTH)
#define MY_PROJ_BUTTON_TOGGLE_X0      (MY_PROJ_BUTTON_MENU_X1 + MY_PROJ_BUTTON_GAP)
#define MY_PROJ_BUTTON_TOGGLE_X1      (MY_PROJ_BUTTON_TOGGLE_X0 + MY_PROJ_BUTTON_WIDTH)
#define MY_PROJ_BUTTON_SAVE_X0        (MY_PROJ_BUTTON_TOGGLE_X1 + MY_PROJ_BUTTON_GAP)
#define MY_PROJ_BUTTON_SAVE_X1        (MY_PROJ_BUTTON_SAVE_X0 + MY_PROJ_BUTTON_WIDTH)
#define MY_PROJ_BUTTON_Y0             (MY_PROJ_BUTTON_AREA_Y)
#define MY_PROJ_BUTTON_Y1             (MY_PROJ_LCD_HEIGHT)


typedef struct
{
    bool initialized;
    bool first_sample_pending;
    bool process_pending;

    uint32_t sample_interval_ms;
    uint8_t samples_required;

    uint32_t last_sample_tick;
    uint32_t total_samples_taken;

    uint32_t sample_buffer[MY_PROJ_SAMPLE_BUFFER_SIZE];
    uint8_t sample_index;
    uint8_t samples_collected;

    uint8_t current_sensor_type;
    uint32_t last_average_raw;
    uint32_t last_min_raw;
    uint32_t last_max_raw;
    bool has_processed_data;
    bool alarm_active;
    bool dev_eui_valid;
    uint8_t dev_eui[8];
    uint8_t last_frame[MY_PROJ_FRAME_SIZE];
    uint8_t last_frame_size;
    uint8_t uplink_counter;
    execution_status_t last_send_status;
    uint32_t last_send_tick;
    uint8_t last_down_payload[MY_PROJ_DOWNLINK_CACHE_SIZE];
    uint16_t last_down_size;
    bool display_initialized;
    bool display_dirty;
    bool sampling_enabled;
    bool flash_snapshot_dirty;
    bool flash_snapshot_saved;
    uint32_t flash_sequence;
    project_flash_snapshot_t flash_snapshot_data;
    bool flash_snapshot_available;
    project_menu_t menu;
} my_project_mode_ctx_t;

static my_project_mode_ctx_t s_ctx;

extern down_list_t *pphead;
extern uint8_t LCD_EN;
extern Pen_Holder Pen_Point;

static void MyProjectMode_FirstEnter(void);
static bool MyProjectMode_HandleSampling(void);
static uint32_t MyProjectMode_ReadCurrentSensorRaw(void);
static bool MyProjectMode_HasEnoughSamples(void);
static void MyProjectMode_ProcessSamples(void);
static void MyProjectMode_GetRecentSamples(uint32_t *out_array, uint8_t count);
static void MyProjectMode_UpdateAlarmIndicator(uint32_t average_raw);
static void MyProjectMode_InitDevEui(void);
static void MyProjectMode_SendAverage(uint32_t average_raw);
static void MyProjectMode_BuildFrame(uint32_t average_raw, uint8_t frame[MY_PROJ_FRAME_SIZE]);
static void MyProjectMode_HandleDownlinkList(down_list_t **list_head);
static void MyProjectMode_InitDisplay(void);
static void MyProjectMode_UpdateDisplay(void);
static void MyProjectMode_DisplayLine(uint16_t row, uint16_t color, const char *text);
static void MyProjectMode_FormatHexPreview(const uint8_t *data, uint16_t length, uint16_t max_bytes, char *buffer, size_t buffer_size);
static void MyProjectMode_HandleTouchInput(void);
static void MyProjectMode_ApplyMenuConfig(const project_menu_config_t *config);
static void MyProjectMode_HandleManualSnapshotSave(void);
static void MyProjectMode_ToggleSampling(void);
static void MyProjectMode_DrawButtons(void);
static void MyProjectMode_DrawButton(uint16_t x0, uint16_t x1, uint16_t color, const char *label);
void MyProjectMode_Process(void)
{
    if (!s_ctx.initialized)
    {
        MyProjectMode_FirstEnter();
        s_ctx.initialized = true;
    }

    MyProjectMode_HandleTouchInput();

    if (ProjectMenu_IsActive(&s_ctx.menu))
    {
        return;
    }

    if (MyProjectMode_HandleSampling())
    {
        if (MyProjectMode_HasEnoughSamples())
        {
            s_ctx.process_pending = true;
        }
    }

    if (s_ctx.process_pending)
    {
        MyProjectMode_ProcessSamples();
    }

    if (s_ctx.display_dirty)
    {
        MyProjectMode_UpdateDisplay();
    }
}

void MyProjectMode_SetSensorType(uint8_t sensor_type)
{
    uint8_t resolved = sensor_type;

    if (resolved != SENSOR_TYPE_LIGHT &&
        resolved != SENSOR_TYPE_PRESSURE &&
        resolved != SENSOR_TYPE_TEMPERATURE &&
        resolved != SENSOR_TYPE_HUMIDITY)
    {
        resolved = SENSOR_TYPE_TEMPERATURE;
    }

    s_ctx.current_sensor_type = resolved;
    s_ctx.samples_collected = 0U;
    s_ctx.total_samples_taken = 0U;
    s_ctx.sample_index = 0U;
    memset(s_ctx.sample_buffer, 0, sizeof(s_ctx.sample_buffer));
    s_ctx.first_sample_pending = true;
    s_ctx.process_pending = false;
    s_ctx.has_processed_data = false;
    s_ctx.last_average_raw = 0U;
    s_ctx.last_min_raw = 0U;
    s_ctx.last_max_raw = 0U;
    s_ctx.display_dirty = true;
}

static void MyProjectMode_FirstEnter(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));

    ProjectMenu_Init(&s_ctx.menu);

    s_ctx.initialized = false;
    s_ctx.first_sample_pending = true;
    s_ctx.process_pending = false;

    s_ctx.sample_interval_ms = MY_PROJ_DEFAULT_SAMPLE_INTERVAL_MS;
    s_ctx.samples_required = MY_PROJ_DEFAULT_SAMPLE_COUNT;

    s_ctx.last_sample_tick = GET_SYSTEM_TIME;
    MyProjectMode_InitDevEui();

    s_ctx.display_initialized = false;
    s_ctx.display_dirty = true;
    s_ctx.sampling_enabled = true;
    s_ctx.flash_snapshot_dirty = true;
    s_ctx.flash_snapshot_saved = false;
    s_ctx.flash_sequence = 0U;
    memset(&s_ctx.flash_snapshot_data, 0, sizeof(s_ctx.flash_snapshot_data));
    s_ctx.flash_snapshot_available = false;

    ProjectFlashStore_Init();

    project_flash_snapshot_t snapshot;
    bool restored = ProjectFlashStore_Load(&snapshot);
    uint8_t startup_sensor = MY_PROJ_DEFAULT_SENSOR_TYPE;

    if (restored)
    {
        memcpy(s_ctx.dev_eui, snapshot.dev_eui, sizeof(s_ctx.dev_eui));
        s_ctx.dev_eui_valid = true;
        s_ctx.uplink_counter = (uint8_t)(snapshot.uplink_counter & 0xFFU);
        startup_sensor = snapshot.sensor_type;
        s_ctx.last_average_raw = snapshot.sensor_value_raw;
        s_ctx.last_min_raw = snapshot.sensor_value_raw;
        s_ctx.last_max_raw = snapshot.sensor_value_raw;
        s_ctx.has_processed_data = true;
        s_ctx.last_down_size = snapshot.downlink_length;
        if (snapshot.downlink_length > 0U)
        {
            memcpy(s_ctx.last_down_payload, snapshot.downlink, snapshot.downlink_length);
        }
        s_ctx.flash_snapshot_dirty = false;
        s_ctx.flash_snapshot_saved = true;
        s_ctx.flash_sequence = ProjectFlashStore_GetCurrentSequence();
        s_ctx.flash_snapshot_data = snapshot;
        s_ctx.flash_snapshot_available = true;
    }

    MyProjectMode_SetSensorType(startup_sensor);

    if (restored)
    {
        s_ctx.has_processed_data = true;
        s_ctx.last_min_raw = s_ctx.last_average_raw;
        s_ctx.last_max_raw = s_ctx.last_average_raw;
        s_ctx.display_dirty = true;
        debug_printf("\r\n[Project Mode] restore snapshot seq:%lu\r\n", (unsigned long)s_ctx.flash_sequence);
    }
    else
    {
        debug_printf("\r\n[Project Mode] init...\r\n");
    }
}

static bool MyProjectMode_HandleSampling(void)
{
    if (!s_ctx.sampling_enabled)
    {
        return false;
    }

    if (s_ctx.samples_required == 0U)
    {
        return false;
    }

    uint32_t now_tick = GET_SYSTEM_TIME;
    bool should_sample = false;

    if (s_ctx.first_sample_pending)
    {
        should_sample = true;
    }
    else if (SUBTRANCTION_CORSS_ZERO(now_tick, s_ctx.last_sample_tick) >= s_ctx.sample_interval_ms)
    {
        should_sample = true;
    }

    if (!should_sample)
    {
        return false;
    }

    uint32_t raw_value = MyProjectMode_ReadCurrentSensorRaw();

    s_ctx.sample_buffer[s_ctx.sample_index] = raw_value;
    s_ctx.sample_index = (uint8_t)((s_ctx.sample_index + 1U) % MY_PROJ_SAMPLE_BUFFER_SIZE);

    if (s_ctx.samples_collected < s_ctx.samples_required)
    {
        s_ctx.samples_collected++;
    }

    s_ctx.total_samples_taken++;
    s_ctx.first_sample_pending = false;
    s_ctx.last_sample_tick = now_tick;

    debug_printf("[Project] sample #%lu raw:%lu stored:%u/%u tick:%lu sensor_type:0x%02X\r\n",
                 (unsigned long)s_ctx.total_samples_taken,
                 (unsigned long)raw_value,
                 (unsigned int)s_ctx.samples_collected,
                 (unsigned int)s_ctx.samples_required,
                 (unsigned long)now_tick,
                 (unsigned int)s_ctx.current_sensor_type);

    s_ctx.display_dirty = true;

    return true;
}

static uint32_t MyProjectMode_ReadCurrentSensorRaw(void)
{
    uint32_t value = 0U;

    switch (s_ctx.current_sensor_type)
    {
    case SENSOR_TYPE_LIGHT:
    {
        float lux = OPT3001_Get_Lux();
        if (lux < 0.0f)
        {
            lux = 0.0f;
        }
        value = (uint32_t)((lux * 1000.0f) + 0.5f);
        break;
    }

    case SENSOR_TYPE_PRESSURE:
    {
        float pressure_pa = MPL3115_ReadPressure();
        if (pressure_pa < 0.0f)
        {
            pressure_pa = 0.0f;
        }
        value = (uint32_t)(pressure_pa + 0.5f);
        break;
    }

    case SENSOR_TYPE_HUMIDITY:
    {
        uint16_t raw = HDC1000_Read_Humidi();
        float humidity = ((float)raw / 65536.0f) * 100.0f;
        if (humidity < 0.0f)
        {
            humidity = 0.0f;
        }
        else if (humidity > 100.0f)
        {
            humidity = 100.0f;
        }
        value = (uint32_t)((humidity * 1000.0f) + 0.5f);
        break;
    }

    case SENSOR_TYPE_TEMPERATURE:
    default:
    {
        uint16_t raw = HDC1000_Read_Temper();
        float temperature_c = ((float)raw / 65536.0f) * 165.0f - 40.0f;
        value = (uint32_t)((temperature_c * 1000.0f) + 0.5f);
        break;
    }
    }

    return value;
}

static bool MyProjectMode_HasEnoughSamples(void)
{
    return (s_ctx.samples_required > 0U) &&
           (s_ctx.samples_collected >= s_ctx.samples_required);
}

static void MyProjectMode_ProcessSamples(void)
{
    uint8_t count = s_ctx.samples_required;
    uint32_t temp_buffer[MY_PROJ_SAMPLE_BUFFER_SIZE];

    MyProjectMode_GetRecentSamples(temp_buffer, count);

    uint32_t max_value = 0U;
    uint32_t min_value = UINT32_MAX;
    uint64_t sum = 0ULL;

    for (uint8_t i = 0; i < count; ++i)
    {
        uint32_t value = temp_buffer[i];
        if (value > max_value)
        {
            max_value = value;
        }
        if (value < min_value)
        {
            min_value = value;
        }
        sum += value;
    }

    if (count >= 3U)
    {
        sum -= max_value;
        sum -= min_value;
        count -= 2U;
    }

    uint32_t average = 0U;
    if (count > 0U)
    {
        average = (uint32_t)(sum / count);
    }

    debug_printf("[Project] processed avg:%lu (raw units), after removing extremes\r\n",
                 (unsigned long)average);

    MyProjectMode_UpdateAlarmIndicator(average);
    MyProjectMode_SendAverage(average);

    s_ctx.last_average_raw = average;
    s_ctx.last_min_raw = min_value;
    s_ctx.last_max_raw = max_value;
    s_ctx.has_processed_data = true;
    s_ctx.flash_snapshot_dirty = true;
    s_ctx.flash_snapshot_saved = false;

    s_ctx.samples_collected = 0;
    s_ctx.total_samples_taken = 0;
    s_ctx.sample_index = 0;
    memset(s_ctx.sample_buffer, 0, sizeof(s_ctx.sample_buffer));
    s_ctx.first_sample_pending = true;
    s_ctx.process_pending = false;
    s_ctx.display_dirty = true;
}

static void MyProjectMode_GetRecentSamples(uint32_t *out_array, uint8_t count)
{
    uint8_t needed = count;
    uint8_t available = s_ctx.samples_collected;
    uint8_t idx;
    uint8_t i;

    if (needed > available)
    {
        needed = available;
    }

    if (needed == 0U)
    {
        return;
    }

    idx = s_ctx.sample_index;
    for (i = 0; i < needed; ++i)
    {
        if (idx == 0U)
        {
            idx = MY_PROJ_SAMPLE_BUFFER_SIZE;
        }
        idx--;
        out_array[needed - 1U - i] = s_ctx.sample_buffer[idx];
    }
}

static void MyProjectMode_UpdateAlarmIndicator(uint32_t average_raw)
{
    uint32_t threshold = 0UL;
    bool alarm = false;

    LEDWAKE_OFF;
    LEDMODE_OFF;
    LEDBUSY_OFF;
    LEDSTAT_OFF;

    switch (s_ctx.current_sensor_type)
    {
    case SENSOR_TYPE_LIGHT:
        threshold = LIGHT_THRESHOLD_RAW;
        if (threshold > 0UL && average_raw >= threshold)
        {
            alarm = true;
            LEDWAKE_ON;
        }
        break;

    case SENSOR_TYPE_PRESSURE:
        threshold = PRESSURE_THRESHOLD_RAW;
        if (threshold > 0UL && average_raw >= threshold)
        {
                alarm = true;
                LEDMODE_ON;
                //修改要求
                //LEDBUSY_ON;
        }
        break;

    case SENSOR_TYPE_TEMPERATURE:
        threshold = TEMPERATURE_THRESHOLD_RAW;
        if (threshold > 0UL && average_raw >= threshold)
        {
            alarm = true;
            LEDBUSY_ON;
            //修改要求
            //LEDMODE_ON;i
        }
        break;

    case SENSOR_TYPE_HUMIDITY:
        threshold = HUMIDITY_THRESHOLD_RAW;
        if (threshold > 0UL && average_raw >= threshold)
        {
            alarm = true;
            LEDSTAT_ON;
        }
        break;

    default:
        break;
    }

    s_ctx.alarm_active = alarm;
}

static void MyProjectMode_InitDevEui(void)
{
    static const uint8_t dev_eui_bytes[8] = { 0x00, 0x95, 0x69, 0x00, 0x00, 0x02, 0x7B, 0x8A };
    memcpy(s_ctx.dev_eui, dev_eui_bytes, sizeof(s_ctx.dev_eui));
    s_ctx.dev_eui_valid = true;
    s_ctx.display_dirty = true;
}

static void MyProjectMode_BuildFrame(uint32_t average_raw, uint8_t frame[MY_PROJ_FRAME_SIZE])
{
    uint32_t integer_part = average_raw / 1000U;
    uint32_t decimal_part = (average_raw % 1000U) / 10U;

    frame[0] = MY_PROJ_FRAME_HEADER;
    frame[1] = s_ctx.dev_eui[6];
    frame[2] = s_ctx.dev_eui[7];
    frame[3] = s_ctx.current_sensor_type;
    frame[4] = s_ctx.uplink_counter;
    frame[5] = (uint8_t)((integer_part >> 8) & 0xFFU);
    frame[6] = (uint8_t)(integer_part & 0xFFU);
    frame[7] = (uint8_t)(decimal_part & 0xFFU);
    frame[8] = MY_PROJ_FRAME_TAIL;
}

static void MyProjectMode_HandleDownlinkList(down_list_t **list_head)
{
    uint16_t previous_down_size = s_ctx.last_down_size;
    s_ctx.last_down_size = 0;
    if (list_head == NULL || *list_head == NULL)
    {
        if (previous_down_size != 0U)
        {
            s_ctx.display_dirty = true;
            s_ctx.flash_snapshot_dirty = true;
            s_ctx.flash_snapshot_saved = false;
        }
        return;
    }

    down_list_t *node = *list_head;
    bool updated = false;
    while (node != NULL)
    {
        down_list_t *next = node->next;

        if (node->down_info.business_data != NULL && node->down_info.size > 0U)
        {
            uint16_t copy_len = node->down_info.size;
            if (copy_len > MY_PROJ_DOWNLINK_CACHE_SIZE)
            {
                copy_len = MY_PROJ_DOWNLINK_CACHE_SIZE;
            }
            memcpy(s_ctx.last_down_payload, node->down_info.business_data, copy_len);
            s_ctx.last_down_size = copy_len;
            free(node->down_info.business_data);
            updated = true;
        }

        free(node);
        node = next;
    }

    *list_head = NULL;
    if (updated || previous_down_size != s_ctx.last_down_size)
    {
        s_ctx.display_dirty = true;
        s_ctx.flash_snapshot_dirty = true;
        s_ctx.flash_snapshot_saved = false;
    }
}

static void MyProjectMode_SendAverage(uint32_t average_raw)
{
    if (!s_ctx.dev_eui_valid)
    {
        s_ctx.display_dirty = true;
        return;
    }

    uint8_t frame[MY_PROJ_FRAME_SIZE];
    MyProjectMode_BuildFrame(average_raw, frame);

    memcpy(s_ctx.last_frame, frame, MY_PROJ_FRAME_SIZE);
    s_ctx.last_frame_size = MY_PROJ_FRAME_SIZE;

    s_ctx.last_send_status = nodeDataCommunicate(frame, MY_PROJ_FRAME_SIZE, &pphead);
    s_ctx.last_send_tick = GET_SYSTEM_TIME;

    s_ctx.uplink_counter = (uint8_t)(s_ctx.uplink_counter + 1U);

    MyProjectMode_HandleDownlinkList(&pphead);
    s_ctx.display_dirty = true;
}

static void MyProjectMode_HandleTouchInput(void)
{
    if (!LCD_EN)
    {
        return;
    }

    if (Pen_Point.Key_Sta == 0U)
    {
        return;
    }

    uint16_t touch_x = (uint16_t)Pen_Point.X0;
    uint16_t touch_y = (uint16_t)Pen_Point.Y0;
    Pen_Point.Key_Sta = 0U;

    if (ProjectMenu_IsActive(&s_ctx.menu))
    {
        uint8_t events = ProjectMenu_HandleTouch(&s_ctx.menu, touch_x, touch_y);
        if ((events & PROJECT_MENU_EVENT_REFRESH) != 0U)
        {
            ProjectMenu_Draw(&s_ctx.menu);
        }
        if ((events & PROJECT_MENU_EVENT_APPLY) != 0U)
        {
            project_menu_config_t cfg;
            ProjectMenu_GetPendingConfig(&s_ctx.menu, &cfg);
            MyProjectMode_ApplyMenuConfig(&cfg);
        }
        if ((events & PROJECT_MENU_EVENT_CLOSE) != 0U)
        {
            ProjectMenu_Close(&s_ctx.menu);
            s_ctx.display_initialized = false;
            s_ctx.display_dirty = true;
        }
    }
    else if (touch_y >= MY_PROJ_BUTTON_Y0)
    {
        if (touch_x >= MY_PROJ_BUTTON_MENU_X0 && touch_x < MY_PROJ_BUTTON_MENU_X1)
        {
            project_menu_config_t current = {
                s_ctx.sample_interval_ms,
                s_ctx.samples_required,
                s_ctx.current_sensor_type
            };
            ProjectMenu_Open(&s_ctx.menu, &current);
            ProjectMenu_Draw(&s_ctx.menu);
        }
        else if (touch_x >= MY_PROJ_BUTTON_TOGGLE_X0 && touch_x < MY_PROJ_BUTTON_TOGGLE_X1)
        {
            MyProjectMode_ToggleSampling();
        }
        else if (touch_x >= MY_PROJ_BUTTON_SAVE_X0 && touch_x < MY_PROJ_BUTTON_SAVE_X1)
        {
            MyProjectMode_HandleManualSnapshotSave();
        }
    }
}

static void MyProjectMode_ApplyMenuConfig(const project_menu_config_t *config)
{
    if (config == NULL)
    {
        return;
    }

    uint32_t prev_interval = s_ctx.sample_interval_ms;
    uint8_t prev_samples = s_ctx.samples_required;
    uint8_t prev_sensor = s_ctx.current_sensor_type;

    s_ctx.sample_interval_ms = config->sample_interval_ms;
    s_ctx.samples_required = config->sample_count;
    s_ctx.last_sample_tick = GET_SYSTEM_TIME;

    MyProjectMode_SetSensorType(config->sensor_type);

    if (prev_interval != s_ctx.sample_interval_ms ||
        prev_samples != s_ctx.samples_required ||
        prev_sensor != s_ctx.current_sensor_type)
    {
        s_ctx.flash_snapshot_dirty = true;
        s_ctx.flash_snapshot_saved = false;
    }

    debug_printf("[Project Menu] apply interval:%lu ms samples:%u sensor:0x%02X\r\n",
                 (unsigned long)s_ctx.sample_interval_ms,
                 (unsigned int)s_ctx.samples_required,
                 (unsigned int)s_ctx.current_sensor_type);
}

static void MyProjectMode_HandleManualSnapshotSave(void)
{
    if (s_ctx.sampling_enabled)
    {
        debug_printf("[Project Flash] stop sampling before saving\r\n");
        s_ctx.display_dirty = true;
        return;
    }

    if (!s_ctx.has_processed_data)
    {
        debug_printf("[Project Flash] no processed data to save\r\n");
        s_ctx.display_dirty = true;
        return;
    }

    project_flash_snapshot_t snapshot;
    memset(&snapshot, 0, sizeof(snapshot));

    memcpy(snapshot.dev_eui, s_ctx.dev_eui, sizeof(snapshot.dev_eui));
    snapshot.uplink_counter = (uint32_t)s_ctx.uplink_counter;
    snapshot.sensor_type = s_ctx.current_sensor_type;
    snapshot.sensor_value_raw = s_ctx.last_average_raw;
    snapshot.sensor_value_valid = s_ctx.has_processed_data;
    if (snapshot.sensor_value_valid)
    {
        snapshot.sensor_value_integer = (int32_t)(snapshot.sensor_value_raw / 1000U);
        snapshot.sensor_value_fraction = (uint16_t)(snapshot.sensor_value_raw % 1000U);
    }

    if (s_ctx.last_down_size > PROJECT_FLASH_DOWNLINK_MAX)
    {
        snapshot.downlink_length = PROJECT_FLASH_DOWNLINK_MAX;
    }
    else
    {
        snapshot.downlink_length = s_ctx.last_down_size;
    }

    if (snapshot.downlink_length > 0U)
    {
        memcpy(snapshot.downlink, s_ctx.last_down_payload, snapshot.downlink_length);
    }

    bool saved = ProjectFlashStore_Save(&snapshot);
    if (saved)
    {
        s_ctx.flash_snapshot_dirty = false;
        s_ctx.flash_snapshot_saved = true;
        s_ctx.flash_sequence = ProjectFlashStore_GetCurrentSequence();
        s_ctx.flash_snapshot_data = snapshot;
        s_ctx.flash_snapshot_available = true;
        debug_printf("[Project Flash] save ok seq:%lu\r\n", (unsigned long)s_ctx.flash_sequence);
    }
    else
    {
        s_ctx.flash_snapshot_saved = false;
        s_ctx.flash_snapshot_dirty = true;
        debug_printf("[Project Flash] save failed\r\n");
    }

    s_ctx.display_dirty = true;
}

static void MyProjectMode_ToggleSampling(void)
{
    s_ctx.sampling_enabled = !s_ctx.sampling_enabled;
    if (s_ctx.sampling_enabled)
    {
        s_ctx.first_sample_pending = true;
        s_ctx.last_sample_tick = GET_SYSTEM_TIME;
        debug_printf("[Project] sampling resumed\r\n");
    }
    else
    {
        debug_printf("[Project] sampling stopped\r\n");
    }

    s_ctx.display_dirty = true;
}
static const char *MyProjectMode_GetSensorName(uint8_t sensor_type)
{
    switch (sensor_type)
    {
    case SENSOR_TYPE_LIGHT:
        return "LIGHT";
    case SENSOR_TYPE_PRESSURE:
        return "PRESS";
    case SENSOR_TYPE_TEMPERATURE:
        return "TEMP";
    case SENSOR_TYPE_HUMIDITY:
        return "HUMI";
    default:
        return "UNKNOWN";
    }
}

static uint32_t MyProjectMode_GetAlarmThreshold(uint8_t sensor_type)
{
    switch (sensor_type)
    {
    case SENSOR_TYPE_LIGHT:
        return LIGHT_THRESHOLD_RAW;
    case SENSOR_TYPE_PRESSURE:
        return PRESSURE_THRESHOLD_RAW;
    case SENSOR_TYPE_TEMPERATURE:
        return TEMPERATURE_THRESHOLD_RAW;
    case SENSOR_TYPE_HUMIDITY:
        return HUMIDITY_THRESHOLD_RAW;
    default:
        return 0UL;
    }
}

static void MyProjectMode_FormatHexPreview(const uint8_t *data, uint16_t length, uint16_t max_bytes, char *buffer, size_t buffer_size)
{
    if (buffer_size == 0U)
    {
        return;
    }

    size_t pos = 0U;
    uint16_t bytes_to_print = length;
    if (bytes_to_print > max_bytes)
    {
        bytes_to_print = max_bytes;
    }

    for (uint16_t i = 0U; i < bytes_to_print && pos + 2U < buffer_size; ++i)
    {
        int written = snprintf(&buffer[pos], buffer_size - pos, "%02X", data[i]);
        if (written < 0)
        {
            buffer[pos] = '\0';
            return;
        }
        if ((size_t)written >= buffer_size - pos)
        {
            pos = buffer_size - 1U;
            break;
        }
        pos += (size_t)written;
    }

    if (length > max_bytes && pos + 2U < buffer_size)
    {
        buffer[pos++] = '.';
        buffer[pos++] = '.';
    }

    if (pos >= buffer_size)
    {
        buffer[buffer_size - 1U] = '\0';
    }
    else
    {
        buffer[pos] = '\0';
    }
}

static void MyProjectMode_DisplayLine(uint16_t row, uint16_t color, const char *text)
{
    if (!LCD_EN)
    {
        return;
    }

    uint32_t y_start32 = (uint32_t)row * MY_PROJ_LCD_LINE_HEIGHT;
    if (y_start32 >= MY_PROJ_LCD_HEIGHT)
    {
        return;
    }

    uint16_t y_start = (uint16_t)y_start32;
    uint16_t y_end = (uint16_t)(y_start + MY_PROJ_LCD_LINE_HEIGHT);
    if (y_end > MY_PROJ_LCD_HEIGHT)
    {
        y_end = MY_PROJ_LCD_HEIGHT;
    }

    LCD_Fill(MY_PROJ_LCD_MARGIN_X, y_start, MY_PROJ_LCD_WIDTH, y_end, MY_PROJ_LCD_BG_COLOR);
    LCD_ShowString(MY_PROJ_LCD_MARGIN_X, y_start, (const uint8_t *)text, color);
}

static void MyProjectMode_InitDisplay(void)
{
    if (s_ctx.display_initialized || !LCD_EN)
    {
        return;
    }

    LCD_Clear(MY_PROJ_LCD_BG_COLOR);
    MyProjectMode_DisplayLine(0U, MY_PROJ_LCD_HEADER_COLOR, "[Project Mode]");
    //MyProjectMode_DisplayLine(0U, MY_PROJ_LCD_HEADER_COLOR, "wusongbei-22041227");
    MyProjectMode_DisplayLine(1U, MY_PROJ_LCD_TEXT_COLOR, "LoRaWAN Monitor");
    s_ctx.display_initialized = true;
    s_ctx.display_dirty = true;
}

static void MyProjectMode_UpdateDisplay(void)
{
    if (!LCD_EN)
    {
        s_ctx.display_dirty = false;
        return;
    }

    if (ProjectMenu_IsActive(&s_ctx.menu))
    {
        s_ctx.display_dirty = false;
        return;
    }

    if (!s_ctx.display_initialized)
    {
        MyProjectMode_InitDisplay();
        if (!s_ctx.display_initialized)
        {
            s_ctx.display_dirty = false;
            return;
        }
    }

    char line[64];

    if (s_ctx.dev_eui_valid)
    {
        size_t pos = (size_t)snprintf(line, sizeof(line), "DevEUI: ");
        for (uint8_t i = 0U; i < 8U && pos + 2U < sizeof(line); ++i)
        {
            int written = snprintf(&line[pos], sizeof(line) - pos, "%02X", s_ctx.dev_eui[i]);
            if (written < 0)
            {
                break;
            }
            if ((size_t)written >= sizeof(line) - pos)
            {
                pos = sizeof(line) - 1U;
                break;
            }
            pos += (size_t)written;
        }
        if (pos >= sizeof(line))
        {
            line[sizeof(line) - 1U] = '\0';
        }
    }
    else
    {
        (void)snprintf(line, sizeof(line), "DevEUI: INVALID");
    }
    MyProjectMode_DisplayLine(2U, MY_PROJ_LCD_TEXT_COLOR, line);

    (void)snprintf(line, sizeof(line), "Sensor: %s (0x%02X)",
                   MyProjectMode_GetSensorName(s_ctx.current_sensor_type),
                   (unsigned int)s_ctx.current_sensor_type);
    MyProjectMode_DisplayLine(3U, MY_PROJ_LCD_TEXT_COLOR, line);

    (void)snprintf(line, sizeof(line), "Samples:%3u/%-3u Tot:%lu",
                   (unsigned int)s_ctx.samples_collected,
                   (unsigned int)s_ctx.samples_required,
                   (unsigned long)s_ctx.total_samples_taken);
    MyProjectMode_DisplayLine(4U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.has_processed_data)
    {
        (void)snprintf(line, sizeof(line), "Avg raw:%lu",
                       (unsigned long)s_ctx.last_average_raw);
        MyProjectMode_DisplayLine(5U, MY_PROJ_LCD_TEXT_COLOR, line);

        (void)snprintf(line, sizeof(line), "Min/Max:%lu/%lu",
                       (unsigned long)s_ctx.last_min_raw,
                       (unsigned long)s_ctx.last_max_raw);
        MyProjectMode_DisplayLine(6U, MY_PROJ_LCD_TEXT_COLOR, line);
    }
    else
    {
        MyProjectMode_DisplayLine(5U, MY_PROJ_LCD_TEXT_COLOR, "Avg raw: pending");
        MyProjectMode_DisplayLine(6U, MY_PROJ_LCD_TEXT_COLOR, "Min/Max: --/--");
    }

    uint32_t threshold = MyProjectMode_GetAlarmThreshold(s_ctx.current_sensor_type);
    (void)snprintf(line, sizeof(line), "Alarm:%s Thr:%lu",
                   s_ctx.alarm_active ? "ON " : "OFF",
                   (unsigned long)threshold);
    MyProjectMode_DisplayLine(7U, s_ctx.alarm_active ? MY_PROJ_LCD_WARN_COLOR : MY_PROJ_LCD_OK_COLOR, line);

    if (s_ctx.last_frame_size > 0U)
    {
        char frame_hex[(MY_PROJ_FRAME_SIZE * 2U) + 1U];
        MyProjectMode_FormatHexPreview(s_ctx.last_frame, s_ctx.last_frame_size, s_ctx.last_frame_size, frame_hex, sizeof(frame_hex));
        (void)snprintf(line, sizeof(line), "Frame:%s", frame_hex);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Frame: --");
    }
    MyProjectMode_DisplayLine(8U, MY_PROJ_LCD_TEXT_COLOR, line);

    (void)snprintf(line, sizeof(line), "Send S:%02X T:%lu C:%u",
                   (unsigned int)s_ctx.last_send_status,
                   (unsigned long)s_ctx.last_send_tick,
                   (unsigned int)s_ctx.uplink_counter);
    MyProjectMode_DisplayLine(9U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.last_down_size > 0U)
    {
        char down_hex[(8U * 2U) + 3U];
        MyProjectMode_FormatHexPreview(s_ctx.last_down_payload, s_ctx.last_down_size, 8U, down_hex, sizeof(down_hex));
        (void)snprintf(line, sizeof(line), "Down L:%u %s",
                       (unsigned int)s_ctx.last_down_size,
                       down_hex);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Down: none");
    }
    //MyProjectMode_DisplayLine(10U, MY_PROJ_LCD_TEXT_COLOR, line);
    MyProjectMode_DisplayLine(10U, GREEN, line);

    (void)snprintf(line, sizeof(line), "Sampling:%s", s_ctx.sampling_enabled ? "RUN" : "STOP");
    MyProjectMode_DisplayLine(11U, s_ctx.sampling_enabled ? MY_PROJ_LCD_OK_COLOR : MY_PROJ_LCD_WARN_COLOR, line);

    if (s_ctx.flash_snapshot_dirty)
    {
        (void)snprintf(line, sizeof(line), "Flash: Pending");
    }
    else if (s_ctx.flash_snapshot_available)
    {
        (void)snprintf(line, sizeof(line), "Flash: Saved seq %lu", (unsigned long)s_ctx.flash_sequence);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Flash: No snapshot");
    }
    MyProjectMode_DisplayLine(12U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.flash_snapshot_available)
    {
        size_t pos = (size_t)snprintf(line, sizeof(line), "Snap DevEui:");
        for (uint8_t i = 0U; i < 8U && pos + 2U < sizeof(line); ++i)
        {
            int written = snprintf(&line[pos], sizeof(line) - pos, "%02X", s_ctx.flash_snapshot_data.dev_eui[i]);
            if (written < 0)
            {
                break;
            }
            if ((size_t)written >= sizeof(line) - pos)
            {
                pos = sizeof(line) - 1U;
                break;
            }
            pos += (size_t)written;
        }
        if (pos >= sizeof(line))
        {
            line[sizeof(line) - 1U] = '\0';
        }
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Snap DevEui:-");
    }
    MyProjectMode_DisplayLine(13U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.flash_snapshot_available)
    {
        (void)snprintf(line, sizeof(line), "Snap Count:%lu",
                       (unsigned long)s_ctx.flash_snapshot_data.uplink_counter);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Snap Count:-");
    }
    MyProjectMode_DisplayLine(14U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.flash_snapshot_available && s_ctx.flash_snapshot_data.sensor_value_valid)
    {
        (void)snprintf(line, sizeof(line), "Snap Sensor:%s %ld.%03u",
                       MyProjectMode_GetSensorName(s_ctx.flash_snapshot_data.sensor_type),
                       (long)s_ctx.flash_snapshot_data.sensor_value_integer,
                       (unsigned int)s_ctx.flash_snapshot_data.sensor_value_fraction);
    }
    else if (s_ctx.flash_snapshot_available)
    {
        (void)snprintf(line, sizeof(line), "Snap Sensor:%s -",
                       MyProjectMode_GetSensorName(s_ctx.flash_snapshot_data.sensor_type));
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Snap Sensor:-");
    }
    MyProjectMode_DisplayLine(15U, MY_PROJ_LCD_TEXT_COLOR, line);

    if (s_ctx.flash_snapshot_available && s_ctx.flash_snapshot_data.downlink_length > 0U)
    {
        char snap_hex[(8U * 2U) + 3U];
        MyProjectMode_FormatHexPreview(s_ctx.flash_snapshot_data.downlink,
                                       s_ctx.flash_snapshot_data.downlink_length,
                                       8U,
                                       snap_hex,
                                       sizeof(snap_hex));
        (void)snprintf(line, sizeof(line), "Snap Down:%s", snap_hex);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Snap Down:-");
    }
    MyProjectMode_DisplayLine(16U, MY_PROJ_LCD_TEXT_COLOR, line);

    MyProjectMode_DrawButtons();
    s_ctx.display_dirty = false;
}

static void MyProjectMode_DrawButtons(void)
{
    if (!LCD_EN)
    {
        return;
    }

    LCD_Fill(0U, MY_PROJ_BUTTON_Y0, MY_PROJ_LCD_WIDTH, MY_PROJ_BUTTON_Y1, MY_PROJ_LCD_BG_COLOR);

    MyProjectMode_DrawButton(MY_PROJ_BUTTON_MENU_X0, MY_PROJ_BUTTON_MENU_X1, RED, "Menu");
    MyProjectMode_DrawButton(MY_PROJ_BUTTON_TOGGLE_X0, MY_PROJ_BUTTON_TOGGLE_X1, GREEN,
                             s_ctx.sampling_enabled ? "Stop" : "Start");
    MyProjectMode_DrawButton(MY_PROJ_BUTTON_SAVE_X0, MY_PROJ_BUTTON_SAVE_X1, BLUE, "Save");
}

static void MyProjectMode_DrawButton(uint16_t x0, uint16_t x1, uint16_t color, const char *label)
{
    LCD_Fill(x0, MY_PROJ_BUTTON_Y0, x1, MY_PROJ_BUTTON_Y1, color);

    if (label == NULL)
    {
        return;
    }

    size_t len = strlen(label);
    uint16_t text_width = (uint16_t)(len * 8U);
    uint16_t button_width = (uint16_t)(x1 - x0);
    uint16_t text_x = x0;
    if (button_width > text_width)
    {
        text_x = (uint16_t)(x0 + ((button_width - text_width) / 2U));
    }

    uint16_t text_y = MY_PROJ_BUTTON_Y0;
    if (MY_PROJ_BUTTON_HEIGHT > MY_PROJ_LCD_LINE_HEIGHT)
    {
        text_y = (uint16_t)(MY_PROJ_BUTTON_Y0 + ((MY_PROJ_BUTTON_HEIGHT - MY_PROJ_LCD_LINE_HEIGHT) / 2U));
    }

    LCD_ShowString(text_x, text_y, (const uint8_t *)label, WHITE);
}















