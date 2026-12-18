// Drives an X11 window through the XTest extension, to record the designer
// without a person at the keyboard (docs/screenshots.md).
//
// Build: gcc -O2 -o ~/xt xt.c -lX11 -lXtst
// Usage: xt "part of the window title" cmd... where cmd is
//   m X Y      move the pointer to (X, Y), relative to the window
//   d B / u B  press / release mouse button B (1 left, 2 middle, 4/5 wheel)
//   c B        click button B
//   k NAME     press and release key NAME (an X keysym: a, Return, period)
//   kd NAME / ku NAME   press / release only (modifiers: Control_L, Shift_L)
//   fk NAME    focus the window, then press and release NAME
//   s MS       sleep MS milliseconds
//   f          raise the window and give it the keyboard focus
//   fo         give the window the keyboard focus without raising it
//   p          let the keyboard focus follow the pointer again
// It prints "window at X Y id 0x..." first. Not part of the build: a helper
// for the developer machine, written in C to need only libX11 and libXtst.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Window find(Display* d, Window w, const char* name) {
    char* n = NULL;
    if (XFetchName(d, w, &n) && n) {
        int ok = strstr(n, name) != NULL;
        XFree(n);
        if (ok) return w;
    }
    Window root, parent, *kids = NULL;
    unsigned int count = 0;
    if (!XQueryTree(d, w, &root, &parent, &kids, &count)) return 0;
    Window found = 0;
    for (unsigned int i = 0; i < count && !found; i++) found = find(d, kids[i], name);
    if (kids) XFree(kids);
    return found;
}

int main(int argc, char** argv) {
    Display* d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "no display\n"); return 1; }
    Window root = DefaultRootWindow(d);
    Window w = find(d, root, argv[1]);
    if (!w) { fprintf(stderr, "window not found\n"); return 1; }
    int wx, wy; Window child;
    XTranslateCoordinates(d, w, root, 0, 0, &wx, &wy, &child);
    printf("window at %d %d id 0x%lx\n", wx, wy, (unsigned long)w);
    for (int i = 2; i < argc; i++) {
        const char* c = argv[i];
        if (!strcmp(c, "m")) { int x = atoi(argv[++i]), y = atoi(argv[++i]); XTestFakeMotionEvent(d, -1, wx + x, wy + y, 0); }
        else if (!strcmp(c, "d")) XTestFakeButtonEvent(d, atoi(argv[++i]), True, 0);
        else if (!strcmp(c, "u")) XTestFakeButtonEvent(d, atoi(argv[++i]), False, 0);
        else if (!strcmp(c, "c")) { int b = atoi(argv[++i]); XTestFakeButtonEvent(d, b, True, 0); XFlush(d); usleep(60000); XTestFakeButtonEvent(d, b, False, 0); }
        else if (!strcmp(c, "k") || !strcmp(c, "kd") || !strcmp(c, "ku")) {
            KeyCode k = XKeysymToKeycode(d, XStringToKeysym(argv[++i]));
            if (strcmp(c, "ku")) XTestFakeKeyEvent(d, k, True, 0);
            if (!strcmp(c, "k")) { XFlush(d); usleep(60000); }
            if (strcmp(c, "kd")) XTestFakeKeyEvent(d, k, False, 0);
        }
        else if (!strcmp(c, "fk")) { KeyCode k = XKeysymToKeycode(d, XStringToKeysym(argv[++i])); XSetInputFocus(d, w, RevertToParent, CurrentTime); XTestFakeKeyEvent(d, k, True, 0); XTestFakeKeyEvent(d, k, False, 0); }
        else if (!strcmp(c, "f")) { XRaiseWindow(d, w); XSetInputFocus(d, w, RevertToParent, CurrentTime); }
        else if (!strcmp(c, "fo")) XSetInputFocus(d, w, RevertToPointerRoot, CurrentTime);
        else if (!strcmp(c, "p")) XSetInputFocus(d, PointerRoot, RevertToPointerRoot, CurrentTime);
        else if (!strcmp(c, "s")) { XFlush(d); usleep(atoi(argv[++i]) * 1000); }
        XFlush(d);
        usleep(30000);
    }
    XCloseDisplay(d);
    return 0;
}
