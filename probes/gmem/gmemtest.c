// Headless freedreno check: EGL surfaceless + GLES3. Pass 1 draws an exactly computable pattern into FBO A
// (shader, no blending); pass 2 samples A onto FBO B as a textured quad with texelFetch (what a compositor does);
// pass 3 composites a half-transparent quad over B with blending (load + store of the bin).
// Reads back with glReadPixels and counts pixels that differ, plus the x columns where they fall.
// Usage: gmemtest W H [passes]   Output: one line per pass: "pass N bad=COUNT cols=[x0-x1 ...]"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static GLuint sh(GLenum t, const char *s) {
    GLuint o = glCreateShader(t);
    glShaderSource(o, 1, &s, NULL);
    glCompileShader(o);
    GLint ok; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[2048]; glGetShaderInfoLog(o, sizeof l, NULL, l); fprintf(stderr, "shader: %s\n", l); exit(1); }
    return o;
}
static GLuint prog(const char *fs) {
    static const char *vs = "#version 300 es\nlayout(location=0) in vec2 p; void main(){ gl_Position=vec4(p,0,1); }\n";
    GLuint p = glCreateProgram();
    glAttachShader(p, sh(GL_VERTEX_SHADER, vs));
    glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    return p;
}
static GLuint fbo_tex(int w, int h, GLuint *tex) {
    GLuint f;
    glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "fbo incomplete\n"); exit(1); }
    return f;
}
// The pattern, identical in the shader and on the CPU.
static void expect(int x, int y, unsigned char *o) {
    o[0] = x & 255; o[1] = y & 255; o[2] = ((x >> 8) & 15) | (((y >> 8) & 15) << 4); o[3] = 255;
}
static void report(int pass, int w, int h, const unsigned char *px, int blend) {
    long bad = 0;
    int *colbad = calloc(w, sizeof(int));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned char e[4]; expect(x, y, e);
            if (blend) { // 50% black over the pattern: e/2 with rounding tolerance
                for (int c = 0; c < 3; c++) e[c] = e[c] / 2;
            }
            const unsigned char *p = px + ((size_t)y * w + x) * 4;
            int d = 0;
            for (int c = 0; c < 3; c++) { int dd = abs((int)p[c] - (int)e[c]); if (dd > d) d = dd; }
            if (d > 1) { bad++; colbad[x]++; }
        }
    printf("pass %d %dx%d bad=%ld (%.3f%%) cols=[", pass, w, h, bad, 100.0 * bad / ((double)w * h));
    int shown = 0;
    for (int x = 0; x < w && shown < 24; x++)
        if (colbad[x]) { int x1 = x; while (x1 + 1 < w && colbad[x1 + 1]) x1++; printf("%s%d-%d", shown ? " " : "", x, x1); x = x1; shown++; }
    printf("]");
    // rows too: first few bad row ranges
    int *rowbad = calloc(h, sizeof(int));
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        unsigned char e[4]; expect(x, y, e); if (blend) for (int c = 0; c < 3; c++) e[c] /= 2;
        const unsigned char *p = px + ((size_t)y * w + x) * 4; int d = 0;
        for (int c = 0; c < 3; c++) { int dd = abs((int)p[c] - (int)e[c]); if (dd > d) d = dd; }
        if (d > 1) rowbad[y]++;
    }
    printf(" rows=["); shown = 0;
    for (int y = 0; y < h && shown < 12; y++)
        if (rowbad[y]) { int y1 = y; while (y1 + 1 < h && rowbad[y1 + 1]) y1++; printf("%s%d-%d", shown ? " " : "", y, y1); y = y1; shown++; }
    printf("]\n");
    free(colbad); free(rowbad);
}

int main(int argc, char **argv) {
    int w = argc > 1 ? atoi(argv[1]) : 3504, h = argc > 2 ? atoi(argv[2]) : 2190;
    const char *dump = getenv("GMEMTEST_DUMP");
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(d, NULL, NULL)) { fprintf(stderr, "eglInitialize failed\n"); return 1; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
    if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { fprintf(stderr, "context failed\n"); return 1; }

    GLuint ta, tb, fa = fbo_tex(w, h, &ta), fb = fbo_tex(w, h, &tb);
    GLuint vbo; glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    float q[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);

    GLuint p1 = prog("#version 300 es\nprecision highp float; precision highp int; out vec4 o;\n"
                     "void main(){ ivec2 c=ivec2(gl_FragCoord.xy);\n"
                     " o=vec4(float(c.x&255),float(c.y&255),float(((c.x>>8)&15)|(((c.y>>8)&15)<<4)),255.0)/255.0; }\n");
    GLuint p2 = prog("#version 300 es\nprecision highp float; uniform highp sampler2D t; out vec4 o;\n"
                     "void main(){ o=texelFetch(t, ivec2(gl_FragCoord.xy), 0); }\n");
    static const char *vs2 = "#version 300 es\nlayout(location=0) in vec2 p; layout(location=1) in vec2 tc; out vec2 v; out vec4 junk;"
        " void main(){ v=tc; junk=vec4(p,tc); gl_Position=vec4(p,0,1); }\n";
    GLuint p4 = glCreateProgram();
    glAttachShader(p4, sh(GL_VERTEX_SHADER, vs2));
    glAttachShader(p4, sh(GL_FRAGMENT_SHADER, "#version 300 es\nprecision highp float; uniform highp sampler2D t; in vec2 v; in vec4 junk; out vec4 o;"
        " void main(){ o=texture(t, v) + 0.0*junk; }\n"));
    glLinkProgram(p4);
    GLuint p3 = prog("#version 300 es\nprecision highp float; out vec4 o; void main(){ o=vec4(0,0,0,0.5); }\n");
    unsigned char *px = malloc((size_t)w * h * 4);

    // pass 1: pattern -> A
    glBindFramebuffer(GL_FRAMEBUFFER, fa); glViewport(0, 0, w, h);
    glClearColor(1, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(p1); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    report(1, w, h, px, 0);
    // pass 2: A sampled -> B
    glBindFramebuffer(GL_FRAMEBUFFER, fb); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(p2); glBindTexture(GL_TEXTURE_2D, ta); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    report(2, w, h, px, 0);
    // pass 3: 50% black blended over B (bins must load B's contents)
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(p3); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glDisable(GL_BLEND);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    report(3, w, h, px, 1);
    // pass 4: A copied to B through a grid of G x G quads with varyings (compositor-like), many draws
    int G = getenv("GMEMTEST_GRID") ? atoi(getenv("GMEMTEST_GRID")) : 16;
    if (getenv("GMEMTEST_DS")) { GLuint rb; glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h); glBindFramebuffer(GL_FRAMEBUFFER, fb);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
        glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); }
    glBindFramebuffer(GL_FRAMEBUFFER, fb); glClearColor(1, 0, 1, 1); glClearDepthf(1); glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glUseProgram(p4); glBindTexture(GL_TEXTURE_2D, ta);
    GLuint vb2; glGenBuffers(1, &vb2); glBindBuffer(GL_ARRAY_BUFFER, vb2);
    glEnableVertexAttribArray(1);
    for (int gy = 0; gy < G; gy++) for (int gx = 0; gx < G; gx++) {
        float x0 = (float)gx / G, x1 = (float)(gx + 1) / G, y0 = (float)gy / G, y1 = (float)(gy + 1) / G;
        float v[] = {x0*2-1,y0*2-1,x0,y0, x1*2-1,y0*2-1,x1,y0, x0*2-1,y1*2-1,x0,y1, x1*2-1,y1*2-1,x1,y1};
        glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STREAM_DRAW);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, 0); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void *)8);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    report(4, w, h, px, 0);
    if (getenv("GMEMTEST_BENCH")) { // N frames of the grid copy + a blended overlay, ms per frame
        int n = atoi(getenv("GMEMTEST_BENCH"));
        glFinish(); struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < n; i++) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            glUseProgram(p4);
            for (int gy = 0; gy < G; gy++) for (int gx = 0; gx < G; gx++) {
                float x0 = (float)gx / G, x1 = (float)(gx + 1) / G, y0 = (float)gy / G, y1 = (float)(gy + 1) / G;
                float v[] = {x0*2-1,y0*2-1,x0,y0, x1*2-1,y0*2-1,x1,y0, x0*2-1,y1*2-1,x0,y1, x1*2-1,y1*2-1,x1,y1};
                glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STREAM_DRAW);
                glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, 0); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void *)8);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }
            glEnable(GL_BLEND); glUseProgram(p3); glBindBuffer(GL_ARRAY_BUFFER, vbo);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glDisable(GL_BLEND); glBindBuffer(GL_ARRAY_BUFFER, vb2);
            glFlush();
        }
        glFinish(); clock_gettime(CLOCK_MONOTONIC, &t1);
        printf("bench %dx%d %.2f ms/frame\n", w, h, ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / n);
    }
    if (dump) { FILE *f = fopen(dump, "wb"); fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (size_t i = 0; i < (size_t)w * h; i++) fwrite(px + i * 4, 1, 3, f); fclose(f); }
    return 0;
}
