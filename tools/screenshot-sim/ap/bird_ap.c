#include "../../../apps/bird/main.c"
int sim_touch_autopilot(int *x, int *y) {
    static int was;
    if (s_state != G_PLAY) return -1;
    *x = 184; *y = 200;
    column_t *c = NULL;
    for (int i = 0; i < NCOL; i++) if (s_col[i].x + COL_W > FLY_X - FLY_R && (!c || s_col[i].x < c->x)) c = &s_col[i];
    float target = c ? c->gap_y + c->gap_h * 0.62f : H * 0.5f;
    int want = s_y > target && s_vy > -50;
    if (want && !was) { was = 1; return 1; }
    was = 0; return 0;
}
