/* Freestanding member: state belongs to this load, score belongs to the game. */
static int streak;

int overlay_entry(void *context) {
    int *score = context;
    *score += 100 * ++streak;
    return streak;
}
