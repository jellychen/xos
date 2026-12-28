/**
 * @file locale-type.h
 * @brief Opaque handle shared by locale-aware public headers.
 */

#ifndef MINIOS_USER_LOCALE_TYPE_H
#define MINIOS_USER_LOCALE_TYPE_H

/**
 * @brief A handle created by newlocale or duplocale, owned by the application.
 */
typedef struct MiniOSLocale* locale_t;

#endif
