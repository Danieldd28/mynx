#ifndef LYNX_MUJS_DOM_H
#define LYNX_MUJS_DOM_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mj_node {
    int type;                    /* 1=element, 3=text, 8=comment */
    char *tag;
    char *id;
    char *class;
    struct mj_node *parent;
    struct mj_node *first_child;
    struct mj_node *next_sibling;
    char *text_content;
    int visible;
    void *link_anchor;
    char *on_click;
    char *on_load;
} mj_node_t;

extern mj_node_t *dom_root;
extern mj_node_t *dom_current;

void mj_dom_reset(void);
void mj_dom_free_tree(mj_node_t *node);
void mj_dom_set_current(mj_node_t *node);
mj_node_t *mj_dom_create_node(int type, const char *tag);
void mj_dom_append_child(mj_node_t *parent, mj_node_t *child);
void mj_dom_remove(mj_node_t *node);
void mj_dom_clear_children(mj_node_t *node);
void mj_dom_set_link_anchor(mj_node_t *node, void *anchor);
void mj_dom_set_text(mj_node_t *node, const char *text, int append);
void mj_dom_set_inner_html(mj_node_t *node, const char *html);
void mj_dom_set_style(mj_node_t *node, const char *style);
void mj_dom_set_display(mj_node_t *node, const char *display);
void mj_dom_set_onclick(mj_node_t *node, const char *handler);
void mj_dom_set_onload(mj_node_t *node, const char *handler);
int mj_dom_is_visible(mj_node_t *node);
int mj_dom_consume_dirty(void);
void mj_dom_mark_dirty(void);
mj_node_t *mj_dom_find_by_id(mj_node_t *root, const char *id);
mj_node_t *mj_dom_find_by_anchor(mj_node_t *root, void *anchor);
void mj_dom_pop_to_tag(const char *tag);
void mj_dom_dump_tree(FILE *fp, mj_node_t *node, int depth);

#ifdef __cplusplus
}
#endif

#endif
