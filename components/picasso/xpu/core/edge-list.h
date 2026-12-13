/**
 * @file edge-list.h
 * @brief Sweep geometry for edge list.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_EDGE_LIST_H
#define XOS_PICASSO_XPU_CORE_EDGE_LIST_H

#include "edge.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Intrusive chain of edges in active or boundary order.
 */
struct Triangulator::EdgeList {
    /**
     * @brief Initialize an intrusive chain of edges in active or boundary order.
     */
    EdgeList() : head_(nullptr), tail_(nullptr) {
    }

    /**
     * @brief First linked node or null for an empty chain.
     */
    Edge* head_;

    /**
     * @brief Last linked node or null for an empty chain.
     */
    Edge* tail_;

    /**
     * @brief Splice a node into the ordered chain.
     * @param edge Segment being processed.
     * @param prev Preceding node in traversal order.
     * @param next Following node in traversal order.
     */
    void Insert(Edge* edge, Edge* prev, Edge* next);

    /**
     * @brief Splice a node into the ordered chain.
     * @param edge Segment being processed.
     * @param prev Preceding node in traversal order.
     * @return True when the insertion preserves the active order.
     */
    bool Insert(Edge* edge, Edge* prev);

    /**
     * @brief Link a node after the current tail.
     * @param e Segment being processed.
     */
    void Append(Edge* e) {
        Insert(e, tail_, nullptr);
    }

    /**
     * @brief Unlink a node while retaining its arena storage.
     * @param edge Segment being processed.
     * @return True when the edge was linked.
     */
    bool Remove(Edge* edge);

    /**
     * @brief Detach all nodes without releasing arena storage.
     */
    void RemoveAll() {
        while (head_) {
            this->Remove(head_);
        }
    }

    /**
     * @brief Finish the current monotone chain.
     */
    void Close() {
        if (head_ && tail_) {
            tail_->right_ = head_;
            head_->left_  = tail_;
        }
    }

    /**
     * @brief Test membership in the linked chain.
     * @param edge Segment being processed.
     * @return True if the edge belongs to this chain.
     */
    bool Contains(Edge* edge) const {
        return edge->left_ || edge->right_ || head_ == edge;
    }
};

}

#endif
