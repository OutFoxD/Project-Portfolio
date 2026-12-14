#pragma once
typedef enum { GPIO_NUM_NC = -1, GPIO_NUM_0 = 0 } gpio_num_t;
int gpio_pulldown_en(gpio_num_t); int gpio_pulldown_dis(gpio_num_t);
int gpio_pullup_en(gpio_num_t); int gpio_pullup_dis(gpio_num_t);
