/* form.h - a list of rows driven by arrow keys or the mouse.
 *
 * Rows are rebuilt every frame; the form itself only remembers the selection
 * and the scroll offset.
 */
#ifndef CLUDO_FORM_H
#define CLUDO_FORM_H

#include "term.h"
#include "theme.h"
#include "widgets.h"

#define FORM_MAX 40

typedef enum {
    ROW_ACTION, /* Enter does something                       */
    ROW_CHOICE, /* left/right or Enter cycles through values  */
    ROW_TOGGLE, /* on/off                                     */
    ROW_TEXT,   /* Enter edits                                */
    ROW_HEAD,   /* section title, not selectable              */
    ROW_GAP     /* empty line, not selectable                 */
} RowKind;

typedef struct {
    RowKind kind;
    int id;
    const char *label;
    const char *help;
    char value[64];
    int on;     /* ROW_TOGGLE                                 */
    int tinted; /* draw a coloured marker using tint          */
    Color tint;
} Row;

typedef struct {
    Row row[FORM_MAX];
    int count;
    int sel, top;
    Rect area; /* where it was last drawn, for the mouse */
} Form;

typedef enum { FORM_NONE, FORM_PREV, FORM_NEXT, FORM_PRESS } FormAction;

void form_begin(Form *f);
Row *form_add(Form *f, RowKind kind, int id, const char *label,
              const char *help);
Row *form_selected(Form *f); /* NULL when nothing can be selected */
void form_draw(const Theme *t, Form *f, Rect r, int focused);
/* Moves the selection and reports what to do with the selected row. */
FormAction form_key(Form *f, const Key *k);

#endif
