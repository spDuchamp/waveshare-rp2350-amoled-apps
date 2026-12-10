#include "../../../apps/snake/main.c"
void sim_shot(const char *path);
static int free_space(int sx, int sy) {   // flood fill from (sx,sy)
    static uint8_t seen[ROWS][COLS]; memset(seen, 0, sizeof seen);
    int q[ROWS * COLS][2], h = 0, t = 0, n = 0;
    q[t][0] = sx; q[t][1] = sy; t++; seen[sy][sx] = 1;
    while (h < t) { int x = q[h][0], y = q[h][1]; h++; n++;
        const int d[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
        for (int k = 0; k < 4; k++) { int nx = x + d[k][0], ny = y + d[k][1];
            if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS || seen[ny][nx] || s_occ[ny][nx]) continue;
            seen[ny][nx] = 1; q[t][0] = nx; q[t][1] = ny; t++; } }
    return n;
}
bool sim_autopilot(float *gx, float *gy) {
    if (s_state != G_PLAY) return false;
    static int shot_done;
    if (s_score >= 14 && !shot_done) { shot_done = 1; }
    int hx = s_x[s_head], hy = s_y[s_head];
    const int d[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
    int best = -1; float bs = -1e9f;
    for (int k = 0; k < 4; k++) {
        if (d[k][0] == -s_dx && d[k][1] == -s_dy) continue;
        int nx = hx + d[k][0], ny = hy + d[k][1];
        if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS || s_occ[ny][nx]) continue;
        float sc = -(float)(abs(nx - s_fx) + abs(ny - s_fy));
        if (free_space(nx, ny) < s_len + 2) sc -= 1000;
        if (sc > bs) { bs = sc; best = k; }
    }
    if (best < 0) best = 0;
    *gx = 0.4f * d[best][0]; *gy = 0.4f * d[best][1];
    return true;
}
