#pragma once
#include "../flare/model.h"

// Lens Ghosts の項目に出す、レンズの断面図
namespace flare::ui {

// レンズ・絞り・センサーと、光の道すじを描く。幅いっぱいに置く
void lens_view(const Element& e);

} // namespace flare::ui
