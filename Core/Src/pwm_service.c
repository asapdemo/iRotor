#include "pwm_service.h"

#define PWM_SERVO_COUNT 2U
#define PWM_SERVO_FRAME_MS 20U
/* Position is kept in 1/256 us. Step per 20 ms frame = speed * 20 / 256 us,
 * i.e. about 3.9 us/s per speed unit. */
#define PWM_SERVO_Q8_SHIFT 8U
#define PWM_SERVO_STEP_Q8_PER_SPEED 20UL

typedef struct
{
  uint32_t channel;
  volatile uint32_t position_q8;
  volatile uint16_t target;
  volatile uint8_t speed;
  volatile uint16_t known;          /* last nonzero pulse sent: where the servo physically stands (0 = unknown) */
  volatile uint16_t limit_min;      /* every nonzero target is clamped to limit_min..limit_max (0 = no limit) */
  volatile uint16_t limit_max;
} PWM_Servo_t;

static TIM_HandleTypeDef *pwm_tim1;
static PWM_Servo_t pwm_servos[PWM_SERVO_COUNT] =
{
  {TIM_CHANNEL_4, 0UL, 0U, PWM_SERVICE_SPEED_INSTANT, 0U, 0U, 0U},
  {TIM_CHANNEL_1, 0UL, 0U, PWM_SERVICE_SPEED_INSTANT, 0U, 0U, 0U}
};

static uint32_t PWM_ServiceEnterCritical(void)
{
  uint32_t primask = __get_PRIMASK();

  __disable_irq();
  return primask;
}

static void PWM_ServiceExitCritical(uint32_t primask)
{
  __set_PRIMASK(primask);
}

static void PWM_ServiceWriteServo(PWM_Servo_t *servo, uint16_t position)
{
  servo->position_q8 = (uint32_t)position << PWM_SERVO_Q8_SHIFT;
  if (position != 0U)
  {
    servo->known = position;
  }
  __HAL_TIM_SET_COMPARE(pwm_tim1, servo->channel, position);
}

static void PWM_ServiceSetTarget(PWM_Servo_t *servo, uint16_t value)
{
  servo->target = (value > PWM_SERVICE_SERVO_MAX) ? PWM_SERVICE_SERVO_MAX : value;
  if (servo->target != 0U)
  {
    if ((servo->limit_min != 0U) && (servo->target < servo->limit_min))
    {
      servo->target = servo->limit_min;
    }
    if ((servo->limit_max != 0U) && (servo->target > servo->limit_max))
    {
      servo->target = servo->limit_max;
    }
  }

  /* 0 means "no pulse", so turning the output on or off never ramps through invalid widths.
   * Turning it on starts from the known position (the servo stands there) and ramps to the target;
   * with no known position the target is sent at once. */
  if ((servo->position_q8 == 0UL) && (servo->target != 0U) && (servo->known != 0U) &&
      (servo->speed != PWM_SERVICE_SPEED_INSTANT))
  {
    PWM_ServiceWriteServo(servo, servo->known);
  }
  else if ((servo->speed == PWM_SERVICE_SPEED_INSTANT) || (servo->position_q8 == 0UL) || (servo->target == 0U))
  {
    PWM_ServiceWriteServo(servo, servo->target);
  }
}

static void PWM_ServiceSetSpeed(PWM_Servo_t *servo, uint8_t speed)
{
  servo->speed = speed;
  if (speed == PWM_SERVICE_SPEED_INSTANT)
  {
    PWM_ServiceWriteServo(servo, servo->target);
  }
}

void PWM_ServiceInit(TIM_HandleTypeDef *tim1)
{
  pwm_tim1 = tim1;

  if (pwm_tim1 == NULL)
  {
    Error_Handler();
  }

  PWM_ServiceWriteServo(&pwm_servos[0], 0U);
  PWM_ServiceWriteServo(&pwm_servos[1], 0U);
  if (HAL_TIM_PWM_Start(pwm_tim1, TIM_CHANNEL_4) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_TIM_PWM_Start(pwm_tim1, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }

  __HAL_TIM_CLEAR_FLAG(pwm_tim1, TIM_FLAG_UPDATE);
  HAL_NVIC_SetPriority(TIM1_UP_IRQn, 1U, 0U);
  HAL_NVIC_ClearPendingIRQ(TIM1_UP_IRQn);
  HAL_NVIC_EnableIRQ(TIM1_UP_IRQn);
  __HAL_TIM_ENABLE_IT(pwm_tim1, TIM_IT_UPDATE);
}

void PWM_ServiceApplyDefaults(uint16_t servo1, uint16_t servo2,
                              uint8_t servo1_speed, uint8_t servo2_speed)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  PWM_ServiceSetSpeed(&pwm_servos[0], servo1_speed);
  PWM_ServiceSetSpeed(&pwm_servos[1], servo2_speed);
  PWM_ServiceSetTarget(&pwm_servos[0], servo1);
  PWM_ServiceSetTarget(&pwm_servos[1], servo2);
  PWM_ServiceExitCritical(primask);
}

void PWM_ServiceFrameInterrupt(void)
{
  uint8_t index;

  for (index = 0U; index < PWM_SERVO_COUNT; index++)
  {
    PWM_Servo_t *servo = &pwm_servos[index];
    uint32_t target_q8 = (uint32_t)servo->target << PWM_SERVO_Q8_SHIFT;
    uint32_t step_q8;
    uint32_t position_q8 = servo->position_q8;

    if ((servo->speed == 0U) || (position_q8 == target_q8))
    {
      continue;
    }
    step_q8 = (uint32_t)servo->speed * PWM_SERVO_STEP_Q8_PER_SPEED;

    if (position_q8 < target_q8)
    {
      position_q8 = ((target_q8 - position_q8) > step_q8) ? (position_q8 + step_q8) : target_q8;
    }
    else
    {
      position_q8 = ((position_q8 - target_q8) > step_q8) ? (position_q8 - step_q8) : target_q8;
    }
    servo->position_q8 = position_q8;
    servo->known = (uint16_t)(position_q8 >> PWM_SERVO_Q8_SHIFT);
    __HAL_TIM_SET_COMPARE(pwm_tim1, servo->channel, position_q8 >> PWM_SERVO_Q8_SHIFT);
  }
}

void PWM_ServiceSetLimits(uint8_t index, uint16_t limit_min, uint16_t limit_max)
{
  PWM_Servo_t *servo;
  uint32_t primask;

  if (index >= PWM_SERVO_COUNT)
  {
    return;
  }
  primask = PWM_ServiceEnterCritical();
  servo = &pwm_servos[index];
  servo->limit_min = limit_min;
  servo->limit_max = limit_max;
  if (servo->target != 0U)
  {
    PWM_ServiceSetTarget(servo, servo->target);   /* a target outside the new window is pulled back in */
  }
  PWM_ServiceExitCritical(primask);
}

void PWM_ServiceSetKnownPositions(uint16_t servo1, uint16_t servo2)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  pwm_servos[0].known = (servo1 > PWM_SERVICE_SERVO_MAX) ? 0U : servo1;
  pwm_servos[1].known = (servo2 > PWM_SERVICE_SERVO_MAX) ? 0U : servo2;
  PWM_ServiceExitCritical(primask);
}

uint16_t PWM_ServiceGetKnownPosition(uint8_t index)
{
  uint16_t position;
  uint32_t primask = PWM_ServiceEnterCritical();

  position = (index < PWM_SERVO_COUNT) ? pwm_servos[index].known : 0U;
  PWM_ServiceExitCritical(primask);
  return position;
}

uint8_t PWM_ServiceIsMoving(void)
{
  uint8_t index;
  uint8_t moving = 0U;
  uint32_t primask = PWM_ServiceEnterCritical();

  for (index = 0U; index < PWM_SERVO_COUNT; index++)
  {
    if ((pwm_servos[index].position_q8 >> PWM_SERVO_Q8_SHIFT) != pwm_servos[index].target)
    {
      moving = 1U;
      break;
    }
  }
  PWM_ServiceExitCritical(primask);
  return moving;
}

void PWM_ServiceSetServo1(uint16_t value)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  PWM_ServiceSetTarget(&pwm_servos[0], value);
  PWM_ServiceExitCritical(primask);
}

void PWM_ServiceSetServo2(uint16_t value)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  PWM_ServiceSetTarget(&pwm_servos[1], value);
  PWM_ServiceExitCritical(primask);
}

void PWM_ServiceSetServo1Speed(uint8_t speed)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  PWM_ServiceSetSpeed(&pwm_servos[0], speed);
  PWM_ServiceExitCritical(primask);
}

void PWM_ServiceSetServo2Speed(uint8_t speed)
{
  uint32_t primask = PWM_ServiceEnterCritical();

  PWM_ServiceSetSpeed(&pwm_servos[1], speed);
  PWM_ServiceExitCritical(primask);
}

uint16_t PWM_ServiceGetServo1(void)
{
  uint16_t target;
  uint32_t primask = PWM_ServiceEnterCritical();

  target = pwm_servos[0].target;
  PWM_ServiceExitCritical(primask);
  return target;
}

uint16_t PWM_ServiceGetServo2(void)
{
  uint16_t target;
  uint32_t primask = PWM_ServiceEnterCritical();

  target = pwm_servos[1].target;
  PWM_ServiceExitCritical(primask);
  return target;
}

uint16_t PWM_ServiceGetServo1Position(void)
{
  uint16_t position;
  uint32_t primask = PWM_ServiceEnterCritical();

  position = (uint16_t)(pwm_servos[0].position_q8 >> PWM_SERVO_Q8_SHIFT);
  PWM_ServiceExitCritical(primask);
  return position;
}

uint16_t PWM_ServiceGetServo2Position(void)
{
  uint16_t position;
  uint32_t primask = PWM_ServiceEnterCritical();

  position = (uint16_t)(pwm_servos[1].position_q8 >> PWM_SERVO_Q8_SHIFT);
  PWM_ServiceExitCritical(primask);
  return position;
}

uint8_t PWM_ServiceGetServo1Speed(void)
{
  uint8_t speed;
  uint32_t primask = PWM_ServiceEnterCritical();

  speed = pwm_servos[0].speed;
  PWM_ServiceExitCritical(primask);
  return speed;
}

uint8_t PWM_ServiceGetServo2Speed(void)
{
  uint8_t speed;
  uint32_t primask = PWM_ServiceEnterCritical();

  speed = pwm_servos[1].speed;
  PWM_ServiceExitCritical(primask);
  return speed;
}
