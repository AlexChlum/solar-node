#ifndef SRC_DRV8833_CONTROL_H_
#define SRC_DRV8833_CONTROL_H_

#include <stdbool.h>

/* Returns 0 on success, negative errno on failure. */
int drv8833_control_init(void);
int drv8833_control_set(bool on);
bool drv8833_control_is_on(void);

#endif /* SRC_DRV8833_CONTROL_H_ */