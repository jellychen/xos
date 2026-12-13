/**
 * @file vertex-list.h
 * @brief Sweep geometry for vertex list.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_VERTEX_LIST_H
#define XOS_PICASSO_XPU_CORE_VERTEX_LIST_H

#include "vertex.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Intrusive vertex chain owned by the tessellation arena.
 */
struct Triangulator::VertexList {
    /**
     * @brief Initialize an intrusive vertex chain owned by the tessellation arena.
     */
    VertexList() : head_(nullptr), tail_(nullptr) {
    }

    /**
     * @brief Initialize an intrusive vertex chain owned by the tessellation arena.
     * @param head First linked node.
     * @param tail Final linked node.
     */
    VertexList(Vertex* head, Vertex* tail) : head_(head), tail_(tail) {
    }

    /**
     * @brief First linked node or null for an empty chain.
     */
    Vertex* head_;

    /**
     * @brief Last linked node or null for an empty chain.
     */
    Vertex* tail_;

    /**
     * @brief Splice a node into the ordered chain.
     * @param v Vertex at the current sweep position.
     * @param prev Preceding node in traversal order.
     * @param next Following node in traversal order.
     */
    void Insert(Vertex* v, Vertex* prev, Vertex* next);

    /**
     * @brief Link a node after the current tail.
     * @param v Vertex at the current sweep position.
     */
    void Append(Vertex* v) {
        Insert(v, tail_, nullptr);
    }

    /**
     * @brief Link a node after the current tail.
     * @param list Linked run to process.
     */
    void Append(const VertexList& list) {
        if (!list.head_) {
            return;
        }
        if (tail_) {
            tail_->next_      = list.head_;
            list.head_->prev_ = tail_;
        } else {
            head_ = list.head_;
        }
        tail_ = list.tail_;
    }

    /**
     * @brief Link a node before the current head.
     * @param v Vertex at the current sweep position.
     */
    void Prepend(Vertex* v) {
        Insert(v, nullptr, head_);
    }

    /**
     * @brief Unlink a node while retaining its arena storage.
     * @param v Vertex at the current sweep position.
     */
    void Remove(Vertex* v);

    /**
     * @brief Join the tail and head to form a cyclic contour.
     */
    void Close() {
        if (head_ && tail_) {
            tail_->next_ = head_;
            head_->prev_ = tail_;
        }
    }
};

}

#endif
