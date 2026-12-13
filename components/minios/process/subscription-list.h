/**
 * @file subscription-list.h
 * @brief Intrusive subscription indices shared by epoll and kqueue.
 */

#ifndef MINIOS_PROCESS_SUBSCRIPTION_LIST_H
#define MINIOS_PROCESS_SUBSCRIPTION_LIST_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Adds a member to one index, storing its incoming link for constant-time removal.
 * @param head First member of this index, possibly null.
 * @param item Live record outside this index.
 */
template <auto Next, auto Link, typename T>
void InsertSubscription(T*& head, T& item) noexcept {
    item.*Next = head;
    item.*Link = &head;
    if (head) {
        head->*Link = &(item.*Next);
    }
    head = &item;
}

/**
 * @brief Detaches one record without searching for its predecessor.
 * @param item Record currently linked through the selected pair of fields.
 */
template <auto Next, auto Link, typename T>
void UnlinkSubscription(T& item) noexcept {
    T* next       = item.*Next;
    *(item.*Link) = next;
    if (next) {
        next->*Link = item.*Link;
    }
}

}  // namespace XOS::MiniOS::Detail

#endif
