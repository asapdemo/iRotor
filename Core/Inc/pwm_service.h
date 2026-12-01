#ifndef __PWM_SERVICE_H
#define __PWM_SERVICE_H

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PWM_SERVICE_SERVO_MAX 3000U
/* Servo speed: 0 = hold, 1..254 = about 3.9 us/s per unit, 255 = set the target immediately. */
#define PWM_SERVICE_SPEED_MAX 255U
#define PWM_SERVICE_SPEED_INSTANT 255U

void PWM_ServiceInit(TIM_HandleTypeDef *tim1);
void PWM_ServiceApplyDefaults(uint16_t servo1, uint16_t servo2,
                              uint8_t servo1_speed, uint8_t servo2_speed);
/* Advance the servo ramp once per TIM1 update frame; called from TIM1_UP_IRQHandler. */
void PWM_ServiceFrameInterrupt(void);
void PWM_ServiceSetServo1(uint16_t value);
void PWM_ServiceSetServo2(uint16_t value);
void PWM_ServiceSetServo1Speed(uint8_t speed);
void PWM_ServiceSetServo2Speed(uint8_t speed);
uint16_t PWM_ServiceGetServo1(void);
uint16_t PWM_ServiceGetServo2(void);
uint16_t PWM_ServiceGetServo1Position(void);
uint16_t PWM_ServiceGetServo2Position(void);
uint8_t PWM_ServiceGetServo1Speed(void);
uint8_t PWM_ServiceGetServo2Speed(void);
/* Where the servos physically stand (last nonzero pulse; 0 = unknown). Set at boot from position_service,
 * so turning the output on ramps from there instead of jumping. index: 0 = servo1, 1 = servo2. */
void PWM_ServiceSetKnownPositions(uint16_t servo1, uint16_t servo2);
uint16_t PWM_ServiceGetKnownPosition(uint8_t index);
uint8_t PWM_ServiceIsMoving(void);
/* Hard window for one servo (index 0/1): every nonzero target is clamped into limit_min..limit_max
 * (0 = no limit on that side). Set by azimuth_service from the rotation limits. */
void PWM_ServiceSetLimits(uint8_t index, uint16_t limit_min, uint16_t limit_max);

#ifdef __cplusplus
}
#endif

#endif /* __PWM_SERVICE_H */
