#ifndef UI_BRAND_H
#define UI_BRAND_H

namespace UI {
namespace Brand {

void tick();
void releaseMic();
void claimMic();
void releaseMicClaim();
float micLevel();
void drawMark(float x, float y, float size);

} // namespace Brand
} // namespace UI

#endif
