// NickelFontFix v0.6 -- show Chinese text in Kobo's reading-screen labels (chapter bar, book
// title / page footer) with Kobo's own Chinese font, even when the UI language is English.
// For the Kobo Clara BW (firmware 4.46.x). NOT yet run on a device when this was written.
//
// Why: with an English UI, those labels use a Latin font and fill missing Chinese characters from
// Japanese fonts, which lack many Simplified characters (e.g. 华). Kobo's Chinese UI languages use
// the font "AR UDJingxihei" (stylesheet alias "Sans-SerifZH-Simplified"), which covers both
// Simplified and Traditional.
//
// What this does: when a label in the reading screen gets text that contains Chinese characters,
// it gets the stylesheet rule  font-family: Sans-SerifZH-Simplified;  (a rule on the widget itself
// wins over the application stylesheet). If the label later shows text without Chinese characters,
// its original stylesheet is put back. (v0.1/v0.2 changed the "localeName" property instead; on a
// real device that did not change the font, so it was dropped.)
//
// Safety design:
//   * No libnickel symbols are used at all (nothing to hook, nothing that can be missing).
//   * No touch handling. The trigger is only the paint of a label (observed, never consumed).
//   * Only display properties of labels inside the "ReadingView" are changed.
//   * NEVER writes to /mnt/onboard. Diagnostics go to syslog only (nh_log).
//   * NickelHook failsafe, and an uninstall flag: create an empty file named
//     nickelfontfix_uninstall in the root of the KOBOeReader drive and restart the Kobo.

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QFontInfo>
#include <QFontMetrics>
#include <QLabel>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStyle>
#include <QThread>
#include <QTimerEvent>
#include <QVariant>
#include <QWidget>

#include <string.h>
#include <time.h>

#include <NickelHook.h>

#ifndef NH_VERSION
#define NH_VERSION "dev"
#endif
#define NFF_VER "v0.6"

// true if the text contains at least one Han (CJK ideograph) character
static bool nff_has_han(const unsigned short *s, int n) {
    for (int i = 0; i < n; ++i) {
        const unsigned c = s[i];
        if ((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF))
            return true;
    }
    return false;
}

// How many pixels to pad a vertically centred label so its text baseline stays where it was when
// the font changes from (ascent a1, descent d1) to (a2, d2). Positive: text moved down, pad the bottom.
static int nff_baseline_pad(int a1, int d1, int a2, int d2) {
    const int s = (a2 - d2) - (a1 - d1);        // twice the baseline shift of a centred line
    return (s > 1 || s < -1) ? s : 0;
}

#ifndef NFF_HOST_TEST

namespace {

long long nff_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

// A label we care about: a QLabel, or a class that looks like one, with a readable "text".
bool nff_candidate(QWidget *w, QString *text) {
    const char *cn = w->metaObject()->className();
    if (!qobject_cast<QLabel *>(w) && !strstr(cn, "Label") && !strstr(cn, "Header") && !strstr(cn, "Caption"))
        return false;
    const QVariant tv = w->property("text");
    if (!tv.isValid() || tv.type() != QVariant::String) return false;
    *text = tv.toString();
    return true;
}

// The reading-screen part a widget belongs to: the ReadingView itself, or any ancestor whose
// class name contains "Reading" (e.g. a footer / header widget that is not a child of the view).
QWidget *nff_reading_view_of(QWidget *w) {
    for (QWidget *p = w; p; p = p->parentWidget())
        if (p->objectName() == QLatin1String("ReadingView") || strstr(p->metaObject()->className(), "Reading"))
            return p;
    return 0;
}

// The font rule we put on a label that contains Chinese text. "Sans-SerifZH-Simplified" is the
// alias Kobo itself registers for its Chinese font (AR UDJingxihei); it is the exact family name
// Nickel's own stylesheet uses for the Chinese UI languages.
// v0.6 test build: after fixing a label, append the measured font numbers to its text so they can
// be photographed (a/d = ascent/descent before>after, s = font px, p = padding top/bottom, H = label
// height, h = label top, y = pixel size before). Set to false for a normal build.
static const bool NFF_DIAG = false;

// Measured on a Kobo Clara BW (P365, 4.46.23852): with the Chinese font the text sits about 7 device
// pixels lower than the same label in an English book, so it is moved up by that much. (The label
// is vertically centred, so padding-bottom of 2*N moves the text up by N.)
static const int NFF_UP_PX = 7;

QString nff_rule(int px, int padTop, int padBottom) {
    QString r = QString::fromLatin1("font-family: Sans-SerifZH-Simplified;");
    if (px > 0)        r += QString::fromLatin1(" font-size: %1px;").arg(px);
    if (padTop > 0)    r += QString::fromLatin1(" padding-top: %1px;").arg(padTop);
    if (padBottom > 0) r += QString::fromLatin1(" padding-bottom: %1px;").arg(padBottom);
    return r;
}

QString nff_with_rule(const QString &orig, int px, int padTop, int padBottom) {
    const QString rule = nff_rule(px, padTop, padBottom);
    if (orig.trimmed().isEmpty()) return rule;
    if (orig.contains(QLatin1Char('{'))) return orig + QString::fromLatin1(" *{") + rule + QLatin1String("}");
    return orig + QString::fromLatin1("; ") + rule;
}

// Put the Chinese font on one label and keep the line height and baseline the same as before:
// the Chinese font has a taller line box, which would make the text bigger and push it down.
void nff_apply(QWidget *w) {
    const QFontMetrics m1(w->font());
    const int a1 = m1.ascent(), d1 = m1.descent(), h1 = a1 + d1;
    const int px1 = QFontInfo(w->font()).pixelSize();
    const QString orig = w->styleSheet();
    w->setProperty("nffOrigSS", orig);
    w->setStyleSheet(nff_with_rule(orig, 0, 0, 0));
    QFontMetrics m2(w->font());
    int px = 0;
    if (px1 > 0 && h1 > 0 && m2.ascent() + m2.descent() > h1 + 1) {          // too tall: scale down
        const int h2 = m2.ascent() + m2.descent();
        px = (px1 * h1 + h2 / 2) / h2;
        if (px < 8) px = 8;
        w->setStyleSheet(nff_with_rule(orig, px, 0, 0));
        m2 = QFontMetrics(w->font());
    }
    int padTop = 0, padBottom = 0;
    const int shift = nff_baseline_pad(a1, d1, m2.ascent(), m2.descent());   // >0: text moved down
    if (shift > 0) padBottom = shift; else if (shift < 0) padTop = -shift;
    padBottom += 2 * NFF_UP_PX;
    if (px > 0 || padTop > 0 || padBottom > 0) w->setStyleSheet(nff_with_rule(orig, px, padTop, padBottom));
    if (NFF_DIAG) {
        QString t = w->property("text").toString();
        t += QString::fromLatin1(" [%1/%2>%3/%4 y%5 s%6 p%7/%8 H%9 al%10]")
                 .arg(a1).arg(d1).arg(m2.ascent()).arg(m2.descent()).arg(px1).arg(px).arg(padTop).arg(padBottom)
                 .arg(w->height()).arg(qobject_cast<QLabel *>(w) ? (int)qobject_cast<QLabel *>(w)->alignment() : -1);
        w->setProperty("text", t);
    }
    nh_log("font fix: %s '%s' height %d->%d px %d pad %d/%d", w->metaObject()->className(),
           qPrintable(w->objectName()), h1, m2.ascent() + m2.descent(), px, padTop, padBottom);
}

// Fix `w` itself and every label under it; returns the number of widgets changed.
int nff_fix_tree(QWidget *w, bool top) {
    int changed = 0;
    QList<QWidget *> all;
    if (top) all.append(w);
    all += w->findChildren<QWidget *>();
    for (int i = 0; i < all.size(); ++i) {
        QWidget *x = all[i];
        if (!x->isVisible()) continue;
        QString text;
        if (!nff_candidate(x, &text)) continue;
        const bool han   = nff_has_han(text.utf16(), text.size());
        const bool fixed = x->property("nffOrigSS").isValid();
        if (han == fixed) continue;
        if (han) {
            nff_apply(x);
        } else {
            const QString orig = x->property("nffOrigSS").toString();
            x->setProperty("nffOrigSS", QVariant());
            x->setStyleSheet(orig);
        }
        x->updateGeometry();
        x->update();
        ++changed;
    }
    return changed;
}

class NffFilter : public QObject {
public:
    NffFilter() : QObject(0), m_timer(0), m_winStart(0), m_winCount(0), m_busy(false) {}

    virtual bool eventFilter(QObject *o, QEvent *ev) {
        const QEvent::Type t = ev->type();
        if ((t != QEvent::Paint && t != QEvent::Show && t != QEvent::LayoutRequest) || !o->isWidgetType())
            return false;
        QWidget *w = static_cast<QWidget *>(o);
        if (!nff_reading_view_of(w)) return false;
        if (t == QEvent::Paint) {
            QString text;
            if (!nff_candidate(w, &text)) return false;
            const bool han = nff_has_han(text.utf16(), text.size());
            if (han == w->property("nffOrigSS").isValid()) return false;   // already right
            if (!m_busy && w->isVisible()) {                // fix it now, before this paint draws the text
                m_busy = true;
                nff_fix_tree(w, true);
                m_busy = false;
                return false;
            }
        }
        // LayoutRequest comes right after a label's text changed (before it is repainted),
        // Show when a part of the reading screen appears, Paint is the safety net.
        enqueue(w);
        return false;                                       // never consume anything
    }

protected:
    virtual void timerEvent(QTimerEvent *e) {
        if (e->timerId() != m_timer) return;
        killTimer(m_timer);
        m_timer = 0;
        const long long now = nff_ms();
        if (now - m_winStart > 1000) { m_winStart = now; m_winCount = 0; }
        QList<QPointer<QWidget> > work = m_queue;
        m_queue.clear();
        for (int i = 0; i < work.size(); ++i) {
            if (!work[i]) continue;
            if (m_winCount > 80) continue;                  // something keeps flipping: stand still for a second
            m_winCount += nff_fix_tree(work[i], true);
        }
    }

private:
    void enqueue(QWidget *w) {
        for (int i = 0; i < m_queue.size(); ++i) if (m_queue[i] == w) return;
        if (m_queue.size() > 64) return;
        m_queue.append(QPointer<QWidget>(w));
        if (!m_timer) m_timer = startTimer(0);              // runs right after the current events
    }

    int                        m_timer;
    long long                  m_winStart;
    int                        m_winCount;
    bool                       m_busy;
    QList<QPointer<QWidget> > m_queue;
};

} // namespace

static int nff_init() {
    QCoreApplication *app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread() || !qobject_cast<QApplication *>(app)) {
        nh_log("inactive: no QApplication on the main thread yet");
        return 0;
    }
    app->installEventFilter(new NffFilter());               // no parent: lives as long as the app
    nh_log("NickelFontFix " NFF_VER " active");
    return 0;
}

static struct nh_info NickelFontFixInfo = {
    .name            = "NickelFontFix",
    .desc            = "Chinese text in the reading header/footer uses Kobo's Chinese font in an English UI.",
    .uninstall_flag  = "/mnt/onboard/nickelfontfix_uninstall",   // create this empty file, restart
    .uninstall_xflag = NULL,
    .failsafe_delay  = 30,
};

NickelHook(
    .init = &nff_init,
    .info = &NickelFontFixInfo,
)

#else  // NFF_HOST_TEST ------------------------------------------------------------------

#include <assert.h>
#include <stdio.h>

int main() {
    const unsigned short simp[] = {0x4F59, 0x534E, 0x4F5C};      // 余华作
    const unsigned short trad[] = {0x9918, 0x83EF, 0x4F5C};      // 餘華作
    const unsigned short latin[] = {'P','a','g','e',' ','1'};
    const unsigned short kana[] = {0x3053, 0x3093, 0x306B};
    const unsigned short mixed[] = {'A', ' ', 0x534E};
    assert(nff_has_han(simp, 3) && nff_has_han(trad, 3) && nff_has_han(mixed, 3));
    assert(!nff_has_han(latin, 6) && !nff_has_han(kana, 3) && !nff_has_han(simp, 0));
    assert(nff_baseline_pad(20, 6, 20, 6) == 0);
    assert(nff_baseline_pad(20, 6, 24, 8) == 2 * 0 + ((24 - 8) - (20 - 6)));   // moved down -> positive
    assert(nff_baseline_pad(20, 6, 18, 8) == ((18 - 8) - (20 - 6)));           // moved up -> negative
    printf("all host tests passed\n");
    return 0;
}

#endif
