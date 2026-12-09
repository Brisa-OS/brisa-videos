/*
 * videos 2.0: player de vídeo touch da Estação A13 com decodificação no HARDWARE.
 *   videos ARQUIVO      (sem arquivo: abre o Arquivos em /root/Videos)
 * - O VPU do A13 (cedrus, plugin v4l2codecs do GStreamer) decodifica H.264, VP8 e MPEG-2.
 * - O VPU entrega quadros NV12 "ladrilhados" (blocos 32x32, NV12_32L32) que a GPU não aceita e que
 *   o videoconvert desembaralha devagar demais (24 s para 10 s de vídeo, 27/11). Aqui: parsebin +
 *   decodificador escolhido pelo tipo do fluxo; o app recebe os quadros (fakesink handoff), desembaralha com cópias de 32 bytes (~1 ms/quadro) e a GPU (Mali-400,
 *   OpenGL ES 2 pelo lima) converte YUV->RGB e redimensiona num shader, direto na janela.
 * - Outros formatos (sem VPU) chegam em I420/NV12 pelo gst-libav (software).
 * - Tela: vídeo em cima; barra com ▶/⏸, progresso (tocar = pular), tempo, tela cheia, ✕.
 *   Tocar no vídeo mostra/esconde a barra. Mostra se a decodificação é hardware ou software.
 */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <cairo/cairo-xlib.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/allocators/gstdmabuf.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include "estacao.h"

#define BARRA 78
static Display *d; static Window win, vwin; static int W = 800, H = 480, scr, VW = 800, VH = 402;
static cairo_surface_t *sup; static cairo_t *cr;
static GstElement *pipe_; static int tocando, mostra_barra = 1, tela_cheia, fim, hw = -1;
static gint64 pos_ns, dur_ns; static char msg[200], nome[256];
/* EGL/GLES */
static EGLDisplay edpy; static EGLSurface esurf; static EGLContext ectx;
static GLuint prog, tex_y, tex_uv, vbo; static GLint loc_pos, loc_tc, loc_ty, loc_tuv;
static unsigned char *buf_y, *buf_uv; static int fw, fh, tem_quadro;

static void prioriza_hardware(void) {   /* decodificadores do VPU primeiro na escolha do playbin */
    const char *dec[] = {"v4l2slh264dec", "v4l2slvp8dec", "v4l2slmpeg2dec"};
    for (unsigned i = 0; i < 3; i++) {
        GstPluginFeature *f = gst_registry_lookup_feature(gst_registry_get(), dec[i]);
        if (f) { gst_plugin_feature_set_rank(f, GST_RANK_PRIMARY + 100); gst_object_unref(f); }
    }
}
/* ---- GLES: textura Y (LUMINANCE) + UV (LUMINANCE_ALPHA) -> RGB no shader (BT.601) ---- */
static const char *VS = "attribute vec2 p; attribute vec2 t; varying vec2 v; void main(){ v=t; gl_Position=vec4(p,0.0,1.0); }";
static const char *FS =
    "precision mediump float; varying vec2 v; uniform sampler2D ty; uniform sampler2D tuv;\n"
    "void main(){ float y=1.1643*(texture2D(ty,v).r-0.0625); vec2 c=texture2D(tuv,v).ra-0.5;\n"
    " gl_FragColor=vec4(y+1.5958*c.y, y-0.39173*c.x-0.8129*c.y, y+2.017*c.x, 1.0); }";
static GLuint shader(GLenum t, const char *src) {
    GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, NULL); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[512]; glGetShaderInfoLog(s, sizeof l, NULL, l); fprintf(stderr, "shader: %s\n", l); }
    return s;
}
static int inicia_gl(void) {
    edpy = eglGetDisplay((EGLNativeDisplayType)d);
    if (edpy == EGL_NO_DISPLAY || !eglInitialize(edpy, NULL, NULL)) return -1;
    EGLint at[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE};
    EGLConfig cfg; EGLint n; if (!eglChooseConfig(edpy, at, &cfg, 1, &n) || n < 1) return -1;
    esurf = eglCreateWindowSurface(edpy, cfg, (EGLNativeWindowType)vwin, NULL);
    EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    ectx = eglCreateContext(edpy, cfg, EGL_NO_CONTEXT, ca);
    if (esurf == EGL_NO_SURFACE || ectx == EGL_NO_CONTEXT || !eglMakeCurrent(edpy, esurf, esurf, ectx)) return -1;
    prog = glCreateProgram(); glAttachShader(prog, shader(GL_VERTEX_SHADER, VS)); glAttachShader(prog, shader(GL_FRAGMENT_SHADER, FS));
    glLinkProgram(prog); glUseProgram(prog);
    loc_pos = glGetAttribLocation(prog, "p"); loc_tc = glGetAttribLocation(prog, "t");
    loc_ty = glGetUniformLocation(prog, "ty"); loc_tuv = glGetUniformLocation(prog, "tuv");
    GLuint t[2]; glGenTextures(2, t); tex_y = t[0]; tex_uv = t[1];
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, t[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glGenBuffers(1, &vbo); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    eglSwapInterval(edpy, 1);
    return 0;
}
/* desenha o último quadro, ajustado à janela mantendo a proporção */
static void desenha_video(void) {
    glViewport(0, 0, VW, VH); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (tem_quadro && fw > 0 && fh > 0) {
        double ej = (double)VW / VH, ev = (double)fw / fh, sx = 1, sy = 1;
        if (ev > ej) sy = ej / ev; else sx = ev / ej;
        GLfloat q[] = {-sx, -sy, 0, 1,  sx, -sy, 1, 1,  -sx, sy, 0, 0,  sx, sy, 1, 0};
        glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STREAM_DRAW);
        glEnableVertexAttribArray(loc_pos); glVertexAttribPointer(loc_pos, 2, GL_FLOAT, GL_FALSE, 16, (void *)0);
        glEnableVertexAttribArray(loc_tc); glVertexAttribPointer(loc_tc, 2, GL_FLOAT, GL_FALSE, 16, (void *)8);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tex_y); glUniform1i(loc_ty, 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, tex_uv); glUniform1i(loc_tuv, 1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    eglSwapBuffers(edpy, esurf);
}
/* NV12_32L32 -> NV12 linear: blocos de 32x32 bytes em ordem linear (linha de blocos por linha) */
static void desladrilha(const unsigned char *src, int stride_tiles_x, unsigned char *dst, int w, int h) {
    for (int ty = 0; ty * 32 < h; ty++)
        for (int tx = 0; tx * 32 < w; tx++) {
            const unsigned char *t = src + ((size_t)ty * stride_tiles_x + tx) * 1024;
            int cw = w - tx * 32 < 32 ? w - tx * 32 : 32;
            for (int r = 0; r < 32 && ty * 32 + r < h; r++) memcpy(dst + (size_t)(ty * 32 + r) * w + tx * 32, t + r * 32, cw);
        }
}
/* quadro chega pelo "handoff" do fakesink (thread do GStreamer): desladrilha/copia para o buffer
   de preparo; a thread principal troca os buffers e manda para a GPU. (appsink/decodebin quebravam
   a negociação de memória do decodificador do VPU: "Subclass failed to decide allocation", 27/11) */
static GMutex trava; static unsigned char *prep_y, *prep_uv; static int pw, ph, prep_novo;
static void handoff(GstElement *fs, GstBuffer *b, GstPad *pad, gpointer u) {
    (void)fs; (void)u;
    GstCaps *caps = gst_pad_get_current_caps(pad); if (!caps) return;
    GstVideoInfo info; GstVideoFrame f; int ok = gst_video_info_from_caps(&info, caps); gst_caps_unref(caps);
    /* o VPU escreve direto na RAM: sem sincronizar o cache a CPU lia linhas velhas (zeros) = riscos
       verdes (27/11). DMA_BUF_IOCTL_SYNC antes de ler e depois de terminar. */
    int dfd[4], nd = 0;
    for (guint i = 0; i < gst_buffer_n_memory(b) && nd < 4; i++) {
        GstMemory *m = gst_buffer_peek_memory(b, i);
        if (gst_is_dmabuf_memory(m)) { dfd[nd] = gst_dmabuf_memory_get_fd(m);
            struct dma_buf_sync sy = {DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ}; ioctl(dfd[nd], DMA_BUF_IOCTL_SYNC, &sy); nd++; }
    }
    if (!ok || !gst_video_frame_map(&f, &info, b, GST_MAP_READ)) goto fim_sync;
    int w = GST_VIDEO_INFO_WIDTH(&info), h = GST_VIDEO_INFO_HEIGHT(&info); GstVideoFormat fmt = GST_VIDEO_INFO_FORMAT(&info);
    g_mutex_lock(&trava);
    if (w != pw || h != ph || !prep_y) { free(prep_y); free(prep_uv); pw = w; ph = h; prep_y = malloc((size_t)w * h); prep_uv = malloc((size_t)w * ((h + 1) / 2)); }
    if (hw < 0) hw = fmt == GST_VIDEO_FORMAT_NV12_32L32;
    if (fmt == GST_VIDEO_FORMAT_NV12_32L32) {
        int tx = (w + 31) / 32;
        desladrilha(GST_VIDEO_FRAME_PLANE_DATA(&f, 0), tx, prep_y, w, h);
        desladrilha(GST_VIDEO_FRAME_PLANE_DATA(&f, 1), tx, prep_uv, w, (h + 1) / 2);
    } else if (fmt == GST_VIDEO_FORMAT_NV12) {
        for (int r = 0; r < h; r++) memcpy(prep_y + (size_t)r * w, (unsigned char *)GST_VIDEO_FRAME_PLANE_DATA(&f, 0) + (size_t)r * GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0), w);
        for (int r = 0; r < (h + 1) / 2; r++) memcpy(prep_uv + (size_t)r * w, (unsigned char *)GST_VIDEO_FRAME_PLANE_DATA(&f, 1) + (size_t)r * GST_VIDEO_FRAME_PLANE_STRIDE(&f, 1), w);
    } else {   /* I420: U e V intercalados em UV */
        for (int r = 0; r < h; r++) memcpy(prep_y + (size_t)r * w, (unsigned char *)GST_VIDEO_FRAME_PLANE_DATA(&f, 0) + (size_t)r * GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0), w);
        unsigned char *uu = GST_VIDEO_FRAME_PLANE_DATA(&f, 1), *vv = GST_VIDEO_FRAME_PLANE_DATA(&f, 2);
        int su = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 1), sv = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 2);
        for (int r = 0; r < (h + 1) / 2; r++) for (int c = 0; c < w / 2; c++) { prep_uv[(size_t)r * w + 2 * c] = uu[r * su + c]; prep_uv[(size_t)r * w + 2 * c + 1] = vv[r * sv + c]; }
    }
    prep_novo = 1;
    g_mutex_unlock(&trava);
    gst_video_frame_unmap(&f);
fim_sync:
    for (int i = 0; i < nd; i++) { struct dma_buf_sync sy = {DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ}; ioctl(dfd[i], DMA_BUF_IOCTL_SYNC, &sy); }
}
static int novo_quadro(void) {
    g_mutex_lock(&trava);
    if (!prep_novo) { g_mutex_unlock(&trava); return 0; }
    unsigned char *ty = buf_y, *tuv = buf_uv;   /* troca preparo <-> exibição */
    if (fw != pw || fh != ph) { free(ty); free(tuv); ty = malloc((size_t)pw * ph); tuv = malloc((size_t)pw * ((ph + 1) / 2)); }
    buf_y = prep_y; buf_uv = prep_uv; prep_y = ty; prep_uv = tuv; fw = pw; fh = ph; prep_novo = 0;
    g_mutex_unlock(&trava);
    glBindTexture(GL_TEXTURE_2D, tex_y); glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, fw, fh, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, buf_y);
    glBindTexture(GL_TEXTURE_2D, tex_uv); glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, fw / 2, (fh + 1) / 2, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, buf_uv);
    tem_quadro = 1;
    return 1;
}
/* parsebin entregou um fluxo: vídeo -> decodificador do VPU (ou software) -> fakesink; áudio -> alsasink */
static GstElement *ramo(const char *desc) {
    GError *er = NULL; GstElement *b = gst_parse_bin_from_description(desc, TRUE, &er);
    if (!b) { fprintf(stderr, "videos: %s\n", er ? er->message : desc); if (er) g_error_free(er); return NULL; }
    gst_bin_add(GST_BIN(pipe_), b); gst_element_sync_state_with_parent(b); return b;
}
static void novo_fluxo(GstElement *pb, GstPad *pad, gpointer u) {
    (void)pb; (void)u;
    GstCaps *c = gst_pad_get_current_caps(pad); if (!c) c = gst_pad_query_caps(pad, NULL);
    const char *tipo = gst_structure_get_name(gst_caps_get_structure(c, 0)); GstElement *b = NULL;
    const char *fim_video = "video/x-raw,format={NV12_32L32,NV12,I420} ! fakesink name=saida sync=true signal-handoffs=true";
    char d1[512];
    if (g_str_has_prefix(tipo, "video/")) {
        int mv = 0; gst_structure_get_int(gst_caps_get_structure(c, 0), "mpegversion", &mv);
        const char *dec = !strcmp(tipo, "video/x-h264") ? "v4l2slh264dec" : !strcmp(tipo, "video/x-vp8") ? "v4l2slvp8dec" :
                          (!strcmp(tipo, "video/mpeg") && mv >= 1 && mv <= 2) ? "v4l2slmpeg2dec" : NULL;   /* MPEG-4 parte 2: software */
        GstElementFactory *f = dec ? gst_element_factory_find(dec) : NULL;
        if (f) { gst_object_unref(f); snprintf(d1, sizeof d1, "queue ! %s ! %s", dec, fim_video); }
        else snprintf(d1, sizeof d1, "queue ! decodebin ! videoconvert ! %s", fim_video);   /* sem VPU para este formato */
        b = ramo(d1);
        if (b) { GstElement *fs = gst_bin_get_by_name(GST_BIN(b), "saida"); if (fs) { g_signal_connect(fs, "handoff", G_CALLBACK(handoff), NULL); gst_object_unref(fs); } }
    } else if (g_str_has_prefix(tipo, "audio/")) {
        b = ramo("queue ! decodebin ! audioconvert ! audioresample ! alsasink");
    }
    if (b) { GstPad *sp = gst_element_get_static_pad(b, "sink"); if (gst_pad_link(pad, sp) != GST_PAD_LINK_OK) fprintf(stderr, "videos: não liguei %s\n", tipo); gst_object_unref(sp); }
    gst_caps_unref(c);
}
/* ---- interface ---- */
static void tempo(gint64 ns, char *o, size_t n) { int s = ns > 0 ? (int)(ns / GST_SECOND) : 0; snprintf(o, n, "%d:%02d", s / 60, s % 60); }
static void layout(void) {
    VW = W; VH = mostra_barra ? H - BARRA : H; if (VH < 10) VH = 10;
    XMoveResizeWindow(d, vwin, 0, 0, VW, VH);
}
static void desenha(void) {
    if (!mostra_barra) return;
    cairo_push_group(cr); zonas_limpa(); tema_carrega();
    double y0 = H - BARRA;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, y0, W, BARRA); cairo_fill(cr);
    est_botao(cr, 10, y0 + 12, 70, 54, "", T.ok, 20); zona(10, y0 + 12, 70, 54, 1);
    est_cor(cr, "#ffffff", 1); double cx = 45, cy = y0 + 39;
    if (tocando) { cairo_rectangle(cr, cx - 10, cy - 12, 7, 24); cairo_rectangle(cr, cx + 3, cy - 12, 7, 24); cairo_fill(cr); }
    else { cairo_move_to(cr, cx - 8, cy - 13); cairo_line_to(cr, cx - 8, cy + 13); cairo_line_to(cr, cx + 13, cy); cairo_close_path(cr); cairo_fill(cr); }
    double bx = 150, bw = W - 340, by = y0 + 34;
    est_cor(cr, "#ffffff", 0.25); est_ret(cr, bx, by, bw, 10, 5); cairo_fill(cr);
    if (dur_ns > 0) { est_cor(cr, T.destaque, 1); est_ret(cr, bx, by, bw * pos_ns / dur_ns, 10, 5); cairo_fill(cr); }
    zona(bx, by - 16, bw, 42, 2);
    char t1[16], t2[16]; tempo(pos_ns, t1, sizeof t1); tempo(dur_ns, t2, sizeof t2);
    est_cor(cr, T.barra_txt, 1); est_texto(cr, t1, bx - 10, by + 10, 12, 0, 2, 0); est_texto(cr, t2, bx + bw + 10, by + 10, 12, 0, 0, 0);
    char inf[320]; snprintf(inf, sizeof inf, "%s%s", msg[0] ? msg : nome, hw < 0 ? "" : hw ? "  ·  hardware (VPU + GPU)" : "  ·  software (CPU) + GPU");
    est_cor(cr, "#b9d0e8", 1); est_texto(cr, inf, bx, y0 + 22, 11, 0, 0, bw);
    est_botao(cr, W - 172, y0 + 12, 90, 54, tela_cheia ? "Janela" : "Tela cheia", "#5b7894", 13); zona(W - 172, y0 + 12, 90, 54, 3);
    est_botao(cr, W - 74, y0 + 12, 64, 54, "✕", T.perigo, 20); zona(W - 74, y0 + 12, 64, 54, 4);
    cairo_pop_group_to_source(cr); cairo_rectangle(cr, 0, y0, W, BARRA); cairo_fill(cr);
    cairo_surface_flush(sup); XFlush(d);
}
static void alterna_tela_cheia(void) {
    tela_cheia = !tela_cheia;
    XEvent e = {0}; e.xclient.type = ClientMessage; e.xclient.window = win;
    e.xclient.message_type = XInternAtom(d, "_NET_WM_STATE", False); e.xclient.format = 32;
    e.xclient.data.l[0] = tela_cheia ? 1 : 0; e.xclient.data.l[1] = XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", False);
    XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
}
static void pula(int x) {
    if (dur_ns <= 0) return;
    double bx = 150, bw = W - 340, f = (x - bx) / bw; if (f < 0) f = 0; if (f > 1) f = 1;
    gst_element_seek_simple(pipe_, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT, (gint64)(f * dur_ns));
}
static void play_pause(void) {
    if (fim) { gst_element_seek_simple(pipe_, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH, 0); fim = 0; msg[0] = 0; }
    tocando = !tocando; gst_element_set_state(pipe_, tocando ? GST_STATE_PLAYING : GST_STATE_PAUSED);
}
static void barramento(void) {
    GstBus *bus = gst_element_get_bus(pipe_); GstMessage *m;
    while ((m = gst_bus_pop(bus))) {
        if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_ERROR) {
            GError *er = NULL; gst_message_parse_error(m, &er, NULL);
            snprintf(msg, sizeof msg, "Erro: %s", er ? er->message : "?"); if (er) g_error_free(er); tocando = 0; desenha();
        } else if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS) { tocando = 0; fim = 1; snprintf(msg, sizeof msg, "Fim do vídeo"); desenha(); }
        gst_message_unref(m);
    }
    gst_object_unref(bus);
}
int main(int argc, char **argv) {
    if (argc < 2) { execlp("arquivos", "arquivos", "/root/Videos", (char *)NULL); return 1; }
    gst_init(&argc, &argv);
    prioriza_hardware();
    const char *b = strrchr(argv[1], '/'); snprintf(nome, sizeof nome, "%s", b ? b + 1 : argv[1]);
    if (!(d = XOpenDisplay(NULL))) return 1;
    if (est_unico(d, "videos", argc > 1)) return 0;   /* instância única (28/11): com arquivo, troca pelo novo */
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, "Vídeos", "videos");
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | StructureNotifyMask | KeyPressMask);
    vwin = XCreateSimpleWindow(d, win, 0, 0, W, H - BARRA, 0, 0, BlackPixel(d, scr));
    XSelectInput(d, vwin, ButtonReleaseMask | ExposureMask);
    XMapWindow(d, vwin); XMapRaised(d, win); XSync(d, False);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    if (inicia_gl()) { fprintf(stderr, "videos: EGL/GLES indisponível\n"); snprintf(msg, sizeof msg, "Sem OpenGL ES: não dá para exibir"); }
    /* pipeline: filesrc ! parsebin; os ramos de vídeo/áudio entram em novo_fluxo() */
    g_mutex_init(&trava);
    pipe_ = gst_pipeline_new("videos");
    GstElement *src = gst_element_factory_make("filesrc", NULL), *pb = gst_element_factory_make("parsebin", NULL);
    if (!pipe_ || !src || !pb) { fprintf(stderr, "GStreamer incompleto (parsebin)\n"); return 1; }
    g_object_set(src, "location", argv[1], NULL);
    gst_bin_add_many(GST_BIN(pipe_), src, pb, NULL); gst_element_link(src, pb);
    g_signal_connect(pb, "pad-added", G_CALLBACK(novo_fluxo), NULL);
    gst_element_set_state(pipe_, GST_STATE_PLAYING); tocando = 1;
    int px = 0, alvo = -1; XEvent e; int seg_ant = -1;
    for (;;) {
        while (!XPending(d)) {
            fd_set fs; FD_ZERO(&fs); FD_SET(ConnectionNumber(d), &fs); struct timeval tv = {0, 8000};
            select(ConnectionNumber(d) + 1, &fs, NULL, NULL, &tv);
            if (novo_quadro()) desenha_video();
            barramento();
            gint64 p = 0, du = 0;
            if (gst_element_query_position(pipe_, GST_FORMAT_TIME, &p)) pos_ns = p;
            if (dur_ns <= 0 && gst_element_query_duration(pipe_, GST_FORMAT_TIME, &du)) dur_ns = du;
            if ((int)(pos_ns / GST_SECOND) != seg_ant) { seg_ant = (int)(pos_ns / GST_SECOND); desenha(); }
        }
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) { if (e.xany.window == win) desenha(); else desenha_video(); }
        else if (e.type == ConfigureNotify && e.xany.window == win && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); layout(); desenha(); desenha_video();
        } else if (e.type == KeyPress) {
            KeySym k = XLookupKeysym(&e.xkey, 0);
            if (k == XK_Escape) break; else if (k == XK_space) play_pause(); desenha();
        } else if (e.type == ButtonRelease && e.xany.window == vwin) { mostra_barra = !mostra_barra; layout(); desenha(); desenha_video(); }
        else if (e.type == ButtonPress && e.xany.window == win && e.xbutton.button == 1) {
            px = e.xbutton.x; alvo = zona_em(e.xbutton.x, e.xbutton.y); est_realca(cr, sup, e.xbutton.x, e.xbutton.y); XFlush(d);
        } else if (e.type == ButtonRelease && e.xany.window == win && e.xbutton.button == 1) {
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (z == alvo) { if (z == 1) play_pause(); else if (z == 2) pula(px); else if (z == 3) alterna_tela_cheia(); else if (z == 4) break; }
            desenha();
        }
    }
    gst_element_set_state(pipe_, GST_STATE_NULL); gst_object_unref(pipe_);
    return 0;
}
