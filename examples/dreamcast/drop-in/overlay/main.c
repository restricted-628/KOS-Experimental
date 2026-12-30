/* A whole P1 example in one ELF. No filesystem or disc setup. */
#include <kos.h>
#include "dco_project.h"
#include "images.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

int main(void) {
    const ovl_expected_t *bonus = &dco_project_members[DCO_MEMBER_BONUS].expected;
    ovl_slot_t *slot;
    ovl_load_result_t load;
    int score = 0, streak, result = 1;

    if(ovl_slot_create(&dco_project_slots[DCO_SLOT_GAME], &slot))
        return 1;
    if(ovl_load_memory(slot, ovl_image_bonus, sizeof(ovl_image_bonus), bonus, &load))
        goto done;
    for(int i = 0; i < 2; ++i) {
        if(ovl_call(slot, bonus, &score, &streak))
            goto done;
        printf("Streak %d, score %d\n", streak, score);
    }
    result = score != 300;
done:
    if(ovl_unload(slot) || ovl_slot_destroy(slot))
        return 1;
    return result;
}
