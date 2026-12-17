/**
 * @file mesh-break-through.cc
 * @brief Mesh break through for halfedge mesh.
 */

#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Performs the break through all vertices step for halfedge connectivity.
 */
void Mesh::BreakThroughAllVertices() {
    for (auto v : Vertices()) {
        BreakThrough(v);
    }
}

/**
 * @brief Determines whether the selected elements connect across the mesh.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::BreakThrough(const Vertex v) {
    /*
     * Check that the vertex is valid and not deleted.
     */
    assert(IsValid(v) && !IsDeleted(v));

    std::queue<Vertex> cache;

    /*
     * Push the starting vertex onto the stack.
     */
    cache.push(v);

    /*
     * Process the stack until empty.
     */
    while (!cache.empty()) {
        /*
         * Pop the current vertex off the stack.
         */
        auto current = cache.front();
        cache.pop();

        /*
         * Process the current vertex.
         */
        while (1) {
            auto h0 = GetHalfedge(current);

            auto h1 = NextHalfedge(OppositeHalfedge(h0));

            /*
             * Break through the current vertex and the next halfedge.
             */
            auto v = BreakThrough(current, h0, h1);

            /*
             * Processed, we are done.
             */
            if (current == v) {
                break;
            }

            /*
             * Push the vertex we just processed onto the stack.
             */
            cache.push(v);
        }
    }
}

/**
 * @brief Determines whether the selected elements connect across the mesh.
 * @param v Vertex handle in the active mesh.
 * @param hA Halfedge used for this operation.
 * @param hB Halfedge used for this operation.
 * @return Break through.
 */
Vertex Mesh::BreakThrough(const Vertex v, const Halfedge hA, const Halfedge hB) {
    assert(IsValid(v) && !IsDeleted(v));
    assert(IsValid(hA) && !IsDeleted(hA));
    assert(IsValid(hB) && !IsDeleted(hB));
    assert(hA != hB);

    auto h0  = hA;
    auto h1  = hB;
    auto h0E = GetEdge(h0);
    auto h1E = GetEdge(h1);

    bool isH0EBoundary = IsBoundary(h0E);
    bool isH1EBoundary = IsBoundary(h1E);

    if (isH0EBoundary && isH1EBoundary) {
        do {
            bool findBorder = false;

            if (CwRotatedHalfedge(h0) == h1) {
                auto next = CwRotatedHalfedge(h1);
                while (1) {
                    if (next == h0) {
                        return v;
                    }

                    if (IsBoundary(GetEdge(next))) {
                        findBorder = true;
                        break;
                    }
                    next = CwRotatedHalfedge(next);
                }
            }

            if (findBorder) {
                break;
            }

            if (CwRotatedHalfedge(h1) == h0) {
                auto next = CwRotatedHalfedge(h0);
                while (1) {
                    if (next == h1) {
                        return v;
                    }

                    if (IsBoundary(GetEdge(next))) {
                        findBorder = true;
                        break;
                    }
                    next = CwRotatedHalfedge(next);
                }
            }

            if (findBorder) {
                break;
            }

        } while (0);

        Point  vPoint    = GetPosition(v);
        Vertex newVertex = AddVertex(vPoint);

        Halfedge a = h0;
        Halfedge b = h1;
        if (IsBoundary(b)) {
            std::swap(a, b);
        }

        if (IsBoundary(b)) {
            b = OppositeHalfedge(PrevHalfedge(b));
            assert(!IsBoundary(b));
        }

        auto bOpposite        = OppositeHalfedge(b);
        auto oldBOppositeNext = NextHalfedge(bOpposite);
        auto oldAPrev         = PrevHalfedge(a);

        SetHalfedge(newVertex, a);

        SetHalfedge(v, oldBOppositeNext);

        SetPrevHalfedge(a, bOpposite);
        SetFace(a, {});

        SetVertex(bOpposite, newVertex);
        SetFace(bOpposite, {});
        SetNextHalfedge(bOpposite, a);

        SetNextHalfedge(oldAPrev, oldBOppositeNext);

        auto current = a;
        while (current != b) {
            auto opposite = OppositeHalfedge(current);
            SetVertex(opposite, newVertex);
            current = NextHalfedge(opposite);
        }

        return newVertex;
    }

    if (!isH0EBoundary && !isH1EBoundary) {
        auto oldH0Prev = PrevHalfedge(h0);
        auto oldH0Next = NextHalfedge(h0);

        auto h0Opposite        = OppositeHalfedge(h0);
        auto oldH0OppositeFace = GetFace(h0Opposite);
        auto oldH0OppositePrev = PrevHalfedge(h0Opposite);
        auto oldH0OppositeNext = NextHalfedge(h0Opposite);

        auto h1Opposite        = OppositeHalfedge(h1);
        auto oldH1OppositeFace = GetFace(h1Opposite);
        auto oldH1OppositePrev = PrevHalfedge(h1Opposite);
        auto oldH1OppositeNext = NextHalfedge(h1Opposite);

        Point  vPoint    = GetPosition(v);
        Vertex newVertex = AddVertex(vPoint);

        Halfedge newH00, newH01;
        newH00 = NewEdge();
        newH01 = OppositeHalfedge(newH00);
        Halfedge newH10, newH11;
        newH10 = NewEdge();
        newH11 = OppositeHalfedge(newH10);

        {
            auto v0 = ToVertex(h0);

            SetHalfedge(v0, h0Opposite);

            SetVertex(h0Opposite, v);
            SetFace(h0Opposite, {});
            SetPrevHalfedge(h0Opposite, newH00);
            SetNextHalfedge(h0Opposite, newH10);

            SetVertex(newH00, v0);
            SetFace(newH00, {});
            SetNextHalfedge(newH00, h0Opposite);
            SetPrevHalfedge(newH00, h1Opposite);

            SetVertex(newH01, newVertex);
            SetFace(newH01, oldH0OppositeFace);
            SetPrevHalfedge(newH01, oldH0OppositePrev);
            SetNextHalfedge(newH01, oldH0OppositeNext);

            SetHalfedge(oldH0OppositeFace, newH01);

            SetHalfedge(newVertex, newH00);
        }

        {
            auto v1 = ToVertex(h1);

            SetHalfedge(v1, h1Opposite);

            SetVertex(h1Opposite, newVertex);
            SetFace(h1Opposite, {});
            SetPrevHalfedge(h1Opposite, newH10);
            SetNextHalfedge(h1Opposite, newH00);

            SetVertex(newH10, v1);
            SetFace(newH10, {});
            SetPrevHalfedge(newH10, h0Opposite);
            SetNextHalfedge(newH10, h1Opposite);

            SetVertex(newH11, v);
            SetFace(newH11, oldH1OppositeFace);
            SetPrevHalfedge(newH11, oldH1OppositePrev);
            SetNextHalfedge(newH11, oldH1OppositeNext);

            SetHalfedge(oldH1OppositeFace, newH11);
        }

        SetHalfedge(v, newH10);

        auto current = newH00;
        while (current != h1) {
            auto opposite = OppositeHalfedge(current);
            SetVertex(opposite, newVertex);
            current = NextHalfedge(opposite);
        }

        return newVertex;
    }

    if (isH0EBoundary || isH1EBoundary) {
        if (IsBoundary(h1)) {
            std::swap(h0, h1);
            std::swap(h0E, h1E);
            std::swap(isH0EBoundary, isH1EBoundary);
        }

        auto v1                = ToVertex(h1);
        auto oldH0Prev         = PrevHalfedge(h0);
        auto oldH1Face         = GetFace(h1);
        auto oldH1Prev         = PrevHalfedge(h1);
        auto oldH1Next         = NextHalfedge(h1);
        auto h1Opposite        = OppositeHalfedge(h1);
        auto oldH1OppositeFace = GetFace(h1Opposite);
        auto oldH1OppositeLast = PrevHalfedge(h1Opposite);
        auto oldH1OppositeNext = NextHalfedge(h1Opposite);

        Point  vPoint    = GetPosition(v);
        Vertex newVertex = AddVertex(vPoint);

        Halfedge newH10, newH11;
        newH10 = NewEdge();
        newH11 = OppositeHalfedge(newH10);

        SetHalfedge(v, newH10);

        SetHalfedge(v1, h1Opposite);

        SetHalfedge(newVertex, h0);

        SetPrevHalfedge(h0, h1Opposite);

        SetVertex(h1Opposite, newVertex);
        SetFace(h1Opposite, {});
        SetPrevHalfedge(h1Opposite, newH10);
        SetNextHalfedge(h1Opposite, h0);

        SetVertex(newH10, v1);
        SetFace(newH10, {});
        SetPrevHalfedge(newH10, oldH0Prev);
        SetNextHalfedge(newH10, h1Opposite);

        SetVertex(newH11, v);
        SetFace(newH11, oldH1OppositeFace);
        SetPrevHalfedge(newH11, oldH1OppositeLast);
        SetNextHalfedge(newH11, oldH1OppositeNext);

        SetHalfedge(oldH1OppositeFace, newH11);

        auto current = h0;
        while (true) {
            auto opposite = OppositeHalfedge(current);
            SetVertex(opposite, newVertex);
            current = NextHalfedge(opposite);
            if (current == h1) {
                break;
            }
        }

        return newVertex;
    }

    return v;
}

}
