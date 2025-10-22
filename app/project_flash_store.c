#include "project_flash_store.h"

#include <stddef.h>
#include <string.h>

#include "stm32l4xx_hal.h"
#include "stm32l4xx_hal_flash.h"
#include "stm32l4xx_hal_flash_ex.h"

#ifndef PROJECT_FLASH_SLOT0_ADDR
/* 默认使用 Flash 最后 2 页作为快照存储区，如有冲突请在外部重定义。 */
#define PROJECT_FLASH_SLOT0_ADDR   (0x080FF000UL)
#endif

#ifndef PROJECT_FLASH_PAGE_SIZE
#define PROJECT_FLASH_PAGE_SIZE    FLASH_PAGE_SIZE
#endif

#ifndef PROJECT_FLASH_SLOT1_ADDR
#define PROJECT_FLASH_SLOT1_ADDR   (PROJECT_FLASH_SLOT0_ADDR + PROJECT_FLASH_PAGE_SIZE)
#endif

#define PROJECT_FLASH_MAGIC        (0x50464C53UL) /* 'PFLS' */
#define PROJECT_FLASH_VERSION      (0x0001U)

#define PROJECT_FLASH_UNUSED_U8    (0xFFU)

typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint16_t version;
    uint16_t length;
    uint32_t sequence;
    uint8_t  dev_eui[8];
    uint8_t  sensor_type;
    int32_t  sensor_value_integer;
    uint16_t sensor_value_fraction;
    uint16_t reserved1;
    uint32_t uplink_counter;
    uint32_t sensor_value_raw;
    uint8_t  sensor_value_valid;
    uint16_t downlink_length;
    uint8_t  downlink[PROJECT_FLASH_DOWNLINK_MAX];
    uint16_t reserved2;
    uint16_t reserved3;
    uint8_t  reserved_pad[8];
    uint32_t crc32;
} project_flash_record_t;

/* 结构体大小需满足 8 字节对齐，便于按双字写入。 */
typedef char project_flash_record_size_check[(sizeof(project_flash_record_t) % 8U) == 0U ? 1 : -1];

static project_flash_snapshot_t s_cached_snapshot;
static uint32_t s_current_sequence = 0U;
static uint32_t s_active_slot_addr = PROJECT_FLASH_SLOT0_ADDR;
static bool s_has_valid_snapshot = false;

static uint32_t project_flash_crc32(const uint8_t *data, size_t length);
static bool project_flash_read_slot(uint32_t address, project_flash_record_t *out_record);
static bool project_flash_validate_record(const project_flash_record_t *record, project_flash_snapshot_t *snapshot);
static uint32_t project_flash_get_bank(uint32_t address);
static uint32_t project_flash_get_page(uint32_t address);
static bool project_flash_program(uint32_t address, const uint8_t *data, size_t length);
static void project_flash_prepare_record(project_flash_record_t *record, const project_flash_snapshot_t *snapshot, uint32_t sequence);

void ProjectFlashStore_Init(void)
{
    project_flash_record_t slot0;
    project_flash_record_t slot1;
    bool slot0_valid = project_flash_read_slot(PROJECT_FLASH_SLOT0_ADDR, &slot0);
    bool slot1_valid = project_flash_read_slot(PROJECT_FLASH_SLOT1_ADDR, &slot1);
    project_flash_snapshot_t snapshot0;
    project_flash_snapshot_t snapshot1;
    uint32_t seq0 = 0U;
    uint32_t seq1 = 0U;

    if (slot0_valid && project_flash_validate_record(&slot0, &snapshot0))
    {
        seq0 = slot0.sequence;
    }
    else
    {
        slot0_valid = false;
    }

    if (slot1_valid && project_flash_validate_record(&slot1, &snapshot1))
    {
        seq1 = slot1.sequence;
    }
    else
    {
        slot1_valid = false;
    }

    if (!slot0_valid && !slot1_valid)
    {
        memset(&s_cached_snapshot, 0, sizeof(s_cached_snapshot));
        s_current_sequence = 0U;
        s_active_slot_addr = PROJECT_FLASH_SLOT0_ADDR;
        s_has_valid_snapshot = false;
        return;
    }

    if (slot0_valid && (!slot1_valid || seq0 >= seq1))
    {
        s_cached_snapshot = snapshot0;
        s_current_sequence = seq0;
        s_active_slot_addr = PROJECT_FLASH_SLOT0_ADDR;
        s_has_valid_snapshot = true;
    }
    else
    {
        s_cached_snapshot = snapshot1;
        s_current_sequence = seq1;
        s_active_slot_addr = PROJECT_FLASH_SLOT1_ADDR;
        s_has_valid_snapshot = true;
    }
}

bool ProjectFlashStore_HasValidSnapshot(void)
{
    return s_has_valid_snapshot;
}

bool ProjectFlashStore_Load(project_flash_snapshot_t *snapshot)
{
    if (!s_has_valid_snapshot || snapshot == NULL)
    {
        return false;
    }

    *snapshot = s_cached_snapshot;
    return true;
}

bool ProjectFlashStore_Save(const project_flash_snapshot_t *snapshot)
{
    if (snapshot == NULL)
    {
        return false;
    }

    project_flash_snapshot_t sanitized = *snapshot;
    if (sanitized.downlink_length > PROJECT_FLASH_DOWNLINK_MAX)
    {
        sanitized.downlink_length = PROJECT_FLASH_DOWNLINK_MAX;
    }

    /* 多余字节填充为 0，确保 CRC 可重复。 */
    if (sanitized.downlink_length < PROJECT_FLASH_DOWNLINK_MAX)
    {
        memset(&sanitized.downlink[sanitized.downlink_length],
               PROJECT_FLASH_UNUSED_U8,
               PROJECT_FLASH_DOWNLINK_MAX - sanitized.downlink_length);
    }

    uint32_t next_sequence = s_current_sequence + 1U;
    uint32_t target_slot = (s_active_slot_addr == PROJECT_FLASH_SLOT0_ADDR) ? PROJECT_FLASH_SLOT1_ADDR : PROJECT_FLASH_SLOT0_ADDR;
    project_flash_record_t record;
    project_flash_prepare_record(&record, &sanitized, next_sequence);

    HAL_StatusTypeDef status = HAL_FLASH_Unlock();
    if (status != HAL_OK)
    {
        HAL_FLASH_Lock();
        return false;
    }

    FLASH_EraseInitTypeDef erase_init = {0};
    uint32_t page_error = 0U;
    erase_init.TypeErase = FLASH_TYPEERASE_PAGES;
    erase_init.Banks = project_flash_get_bank(target_slot);
    erase_init.Page = project_flash_get_page(target_slot);
    erase_init.NbPages = 1U;

    status = HAL_FLASHEx_Erase(&erase_init, &page_error);
    if (status != HAL_OK || page_error != 0xFFFFFFFFUL)
    {
        HAL_FLASH_Lock();
        return false;
    }

    bool program_ok = project_flash_program(target_slot, (const uint8_t *)&record, sizeof(record));
    HAL_FLASH_Lock();

    if (!program_ok)
    {
        return false;
    }

    s_cached_snapshot = sanitized;
    s_current_sequence = next_sequence;
    s_active_slot_addr = target_slot;
    s_has_valid_snapshot = true;

    return true;
}

uint32_t ProjectFlashStore_GetCurrentSequence(void)
{
    return s_has_valid_snapshot ? s_current_sequence : 0U;
}

static uint32_t project_flash_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;

    for (size_t i = 0U; i < length; ++i)
    {
        crc ^= ((uint32_t)data[i]) << 24;
        for (uint32_t bit = 0U; bit < 8U; ++bit)
        {
            if (crc & 0x80000000UL)
            {
                crc = (crc << 1) ^ 0x04C11DB7UL;
            }
            else
            {
                crc <<= 1;
            }
        }
    }

    return crc ^ 0xFFFFFFFFUL;
}

static bool project_flash_read_slot(uint32_t address, project_flash_record_t *out_record)
{
    if (out_record == NULL)
    {
        return false;
    }

    const project_flash_record_t *stored = (const project_flash_record_t *)address;
    memcpy(out_record, stored, sizeof(project_flash_record_t));

    /* 判断是否完全空白（全 0xFF） */
    const uint8_t *bytes = (const uint8_t *)out_record;
    bool all_ff = true;
    for (size_t i = 0U; i < sizeof(project_flash_record_t); ++i)
    {
        if (bytes[i] != 0xFFU)
        {
            all_ff = false;
            break;
        }
    }
    return !all_ff;
}

static bool project_flash_validate_record(const project_flash_record_t *record, project_flash_snapshot_t *snapshot)
{
    if (record == NULL)
    {
        return false;
    }

    if (record->magic != PROJECT_FLASH_MAGIC ||
        record->version != PROJECT_FLASH_VERSION ||
        record->length != sizeof(project_flash_record_t))
    {
        return false;
    }

    if (record->downlink_length > PROJECT_FLASH_DOWNLINK_MAX)
    {
        return false;
    }

    uint32_t expected_crc = project_flash_crc32((const uint8_t *)record, sizeof(project_flash_record_t) - sizeof(record->crc32));
    if (expected_crc != record->crc32)
    {
        return false;
    }

    if (snapshot != NULL)
    {
        memset(snapshot, 0, sizeof(*snapshot));
        memcpy(snapshot->dev_eui, record->dev_eui, sizeof(record->dev_eui));
        snapshot->sensor_type = record->sensor_type;
        snapshot->sensor_value_integer = record->sensor_value_integer;
        snapshot->sensor_value_fraction = record->sensor_value_fraction;
        snapshot->sensor_value_valid = (record->sensor_value_valid != 0U);
        snapshot->uplink_counter = record->uplink_counter;
        snapshot->sensor_value_raw = record->sensor_value_raw;
        snapshot->downlink_length = record->downlink_length;
        if (record->downlink_length > 0U)
        {
            memcpy(snapshot->downlink, record->downlink, record->downlink_length);
        }
    }

    return true;
}

static uint32_t project_flash_get_bank(uint32_t address)
{
#if defined(FLASH_BANK_2)
    if (address < (FLASH_BASE + FLASH_BANK_SIZE))
    {
        return FLASH_BANK_1;
    }
    return FLASH_BANK_2;
#else
    (void)address;
    return FLASH_BANK_1;
#endif
}

static uint32_t project_flash_get_page(uint32_t address)
{
#if defined(FLASH_BANK_2)
    if (address < (FLASH_BASE + FLASH_BANK_SIZE))
    {
        return (address - FLASH_BASE) / FLASH_PAGE_SIZE;
    }
    return (address - (FLASH_BASE + FLASH_BANK_SIZE)) / FLASH_PAGE_SIZE;
#else
    return (address - FLASH_BASE) / FLASH_PAGE_SIZE;
#endif
}

static bool project_flash_program(uint32_t address, const uint8_t *data, size_t length)
{
    if (length == 0U || data == NULL)
    {
        return false;
    }

    size_t offset = 0U;
    while (offset < length)
    {
        uint64_t word = 0xFFFFFFFFFFFFFFFFULL;
        size_t remaining = length - offset;
        if (remaining >= sizeof(uint64_t))
        {
            memcpy(&word, &data[offset], sizeof(uint64_t));
        }
        else
        {
            memcpy(&word, &data[offset], remaining);
            /* 剩余字节保持为 0xFF */
        }

        HAL_StatusTypeDef status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                                                     address + offset,
                                                     word);
        if (status != HAL_OK)
        {
            return false;
        }
        offset += sizeof(uint64_t);
    }

    return true;
}

static void project_flash_prepare_record(project_flash_record_t *record,
                                         const project_flash_snapshot_t *snapshot,
                                         uint32_t sequence)
{
    memset(record, PROJECT_FLASH_UNUSED_U8, sizeof(*record));

    record->magic = PROJECT_FLASH_MAGIC;
    record->version = PROJECT_FLASH_VERSION;
    record->length = sizeof(project_flash_record_t);
    record->sequence = sequence;
    memcpy(record->dev_eui, snapshot->dev_eui, sizeof(record->dev_eui));
    record->sensor_type = snapshot->sensor_type;
    record->sensor_value_integer = snapshot->sensor_value_integer;
    record->sensor_value_fraction = snapshot->sensor_value_fraction;
    record->sensor_value_valid = snapshot->sensor_value_valid ? 1U : 0U;
    record->uplink_counter = snapshot->uplink_counter;
    record->sensor_value_raw = snapshot->sensor_value_raw;
    record->downlink_length = snapshot->downlink_length;
    if (snapshot->downlink_length > 0U)
    {
        memcpy(record->downlink, snapshot->downlink, snapshot->downlink_length);
    }

    record->crc32 = project_flash_crc32((const uint8_t *)record,
                                        sizeof(project_flash_record_t) - sizeof(record->crc32));
}
