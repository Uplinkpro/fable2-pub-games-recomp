// fablepub - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "generated/default/fablepub_init.h"

class FablepubApp : public rex::app::TitleApp {
 public:
  FablepubApp() : TitleApp("fablepub", kPPCImageConfig) {}
};

REX_TITLE_APP(FablepubApp)
