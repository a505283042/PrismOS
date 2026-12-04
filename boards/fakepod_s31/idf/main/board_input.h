/* SPDX-License-Identifier: MIT */
#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>
#include "aster_idf_runtime.h"
esp_err_t fakepod_input_init(void);
int fakepod_touch_frame(aster_idf_touch_point_t points[ASTER_IDF_MAX_TOUCH]);

int fakepod_imu_read(float *ax,float *ay,float *az,float *gx,float *gy,float *gz);

void fakepod_power_register(void);
