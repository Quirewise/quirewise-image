#ifndef QUIREWISE_IMAGE_PAGE_DOCUMENT_INTERNAL_H
#define QUIREWISE_IMAGE_PAGE_DOCUMENT_INTERNAL_H

#include "quirewise/types/page.h"

int qwimage_page_document_from_document(const QwPageDocument *source,
                                      QwPageDocument *out_page_document);
int qwimage_page_document_validate(const QwPageDocument *document);
void qwimage_page_document_dispose(QwPageDocument *document);
int qwimage_page_document_acquire(const QwPageDocument *document,
                             size_t index,
                             QwPageImage *out_page);
void qwimage_page_document_release(const QwPageDocument *document,
                              QwPageImage *page);

#endif
