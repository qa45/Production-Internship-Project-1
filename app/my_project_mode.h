#ifndef MY_PROJECT_MODE_H
#define MY_PROJECT_MODE_H

#include <stdint.h>

typedef enum {
    MY_PROJECT_SENSOR_LIGHT       = 0x01U,
    MY_PROJECT_SENSOR_PRESSURE    = 0x02U,
    MY_PROJECT_SENSOR_TEMPERATURE = 0x03U,
    MY_PROJECT_SENSOR_HUMIDITY    = 0x04U
} my_project_sensor_type_t;

/**
 * @brief Execute the project mode state machine once.
 *        On the first call it performs all internal initialisation, then
 *        drives sampling, processing, display refresh and uplink handling.
 */
void MyProjectMode_Process(void);

/**
 * @brief  Change the active sensor type used for sampling.
 * @param  sensor_type  One of MY_PROJECT_SENSOR_LIGHT / MY_PROJECT_SENSOR_PRESSURE /
 *         MY_PROJECT_SENSOR_TEMPERATURE / MY_PROJECT_SENSOR_HUMIDITY.
 *         Invalid values fall back to MY_PROJECT_SENSOR_TEMPERATURE.
 */
void MyProjectMode_SetSensorType(uint8_t sensor_type);

#endif /* MY_PROJECT_MODE_H */
