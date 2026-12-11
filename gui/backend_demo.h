#ifndef LANTERN_BACKEND_DEMO_H
#define LANTERN_BACKEND_DEMO_H
#include <stdint.h>
void be_demo_away(int on);        /* pretend the scoring server is gone   */
void be_demo_hold_alerts(int on); /* pretend the alert server is gone     */
void be_demo_seed(const uint8_t *moods, int nm, const uint16_t *phq9, int np,
                  const uint16_t *gad7, int ng);
#endif
