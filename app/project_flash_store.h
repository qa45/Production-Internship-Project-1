#ifndef PROJECT_FLASH_STORE_H
#define PROJECT_FLASH_STORE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 单条快照中下行数据的最大长度。应与项目模式下行缓存保持一致。
 */
#ifndef PROJECT_FLASH_DOWNLINK_MAX
#define PROJECT_FLASH_DOWNLINK_MAX   (64U)
#endif

/**
 * @brief Flash 快照内容。
 *        sensor_value_raw 以千分之一单位存储（与项目模式内部 last_average_raw 保持一致）。
 */
typedef struct
{
    uint8_t  dev_eui[8];
    uint32_t uplink_counter;
    uint8_t  sensor_type;
    int32_t  sensor_value_integer;
    uint16_t sensor_value_fraction;
    uint32_t sensor_value_raw;
    bool     sensor_value_valid;
    uint16_t downlink_length;
    uint8_t  downlink[PROJECT_FLASH_DOWNLINK_MAX];
} project_flash_snapshot_t;

/**
 * @brief 初始化快照存储模块。需在使用前调用一次。
 *        会扫描预留页，缓存最新有效快照并维护序号。
 */
void ProjectFlashStore_Init(void);

/**
 * @brief 查询当前是否存在有效快照。
 */
bool ProjectFlashStore_HasValidSnapshot(void);

/**
 * @brief 将最新快照复制到外部结构。
 * @param[out] snapshot  用于接收快照内容。
 * @return  若存在有效快照且复制成功返回 true。
 */
bool ProjectFlashStore_Load(project_flash_snapshot_t *snapshot);

/**
 * @brief 将快照写入 Flash，并更新内部缓存。
 * @param[in] snapshot   待写入内容；若 downlink_length 超限会自动裁剪。
 * @return  写入成功返回 true；若擦写或编程失败返回 false。
 */
bool ProjectFlashStore_Save(const project_flash_snapshot_t *snapshot);

/**
 * @brief 获取当前缓存快照的序号，若无有效快照则返回 0。
 */
uint32_t ProjectFlashStore_GetCurrentSequence(void);

#ifdef __cplusplus
}
#endif

#endif /* PROJECT_FLASH_STORE_H */
