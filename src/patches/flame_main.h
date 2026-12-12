//
// Created by DiaLight on 9/8/2025.
//

#ifndef FLAME_FLAME_MAIN_H
#define FLAME_FLAME_MAIN_H


namespace dk2 { struct CWorld; }

namespace patch {

    void flameInit(int argc, const char **argv);
    void flameCleanup();
    void flameStaticCleanup();
    void tickEngineGameplayFixes(dk2::CWorld *world);

}


#endif // FLAME_FLAME_MAIN_H
