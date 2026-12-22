// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <tactility/DeviceRef.hpp>
#include <tactility/device.h>
#include <tactility/drivers/grove.h>

/** Finds the I2C controller device exposed by the first grove port currently in I2C mode. */
tt::DeviceRef findGroveI2cDevice();
