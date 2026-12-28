/**
 * @file solid-assemble-compare.cc
 * @brief Replays native assemblies including face and edge provenance.
 */

#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using Kind   = AssemblyOrigin::Kind;
using Change = AssemblyFaceHistory::Change;
using Traces = std::vector<AssemblyFaceHistory>;

/**
 * @brief Checks a release-mode invariant.
 * @param ok Required condition.
 * @param label Failure reason.
 */
void Require(bool ok, const char* label) {
    if (!ok) {
        throw std::runtime_error(label);
    }
}

/**
 * @brief Divides an edge between both its faces while preserving source ancestry.
 * @param a Working assembly.
 */
void SplitEdge(BodyAssembly& a) {
    const auto ends  = a.edges_[0].vertices_;
    const auto mid   = a.Vertex((a.vertices_[ends.x] + a.vertices_[ends.y]) * .5).value();
    const auto left  = a.Line(ends.x, mid).value();
    const auto right = a.Line(mid, ends.y).value();
    a.Piece(left, 0);
    a.Piece(right, left);
    a.Piece(right, 0);
    for (auto& face : a.faces_) {
        auto&                    ring = face->loops_.front();
        std::vector<AssemblyUse> next;
        for (const auto& u : ring) {
            if (u.edge_) {
                next.push_back(u);
                continue;
            }
            next.push_back({u.forward_ ? left : right, u.forward_});
            next.push_back({u.forward_ ? right : left, u.forward_});
        }
        ring = std::move(next);
    }
}

/**
 * @brief Edits identical Rust and C++ native records in stable source numbering.
 * @param a Input being changed.
 * @param traces History descriptors in retained face order.
 * @param mode Deterministic edit class.
 */
void Edit(BodyAssembly& a, Traces& traces, int mode) {
    for (std::uint32_t i = 0; i < 6; ++i) {
        traces.push_back({{{Kind::FACE, i}}, Change::KEPT});
    }
    if (mode == 1) {
        for (auto& f : a.faces_) {
            f->domain_.reset();
            for (auto& u : f->loops_[0]) {
                u.given_.reset();
            }
        }
    } else if (mode == 2) {
        auto f = std::move(a.faces_.front().value());
        a.faces_.front().reset();
        a.faces_.push_back(std::move(f));
        std::rotate(traces.begin(), traces.begin() + 1, traces.end());
    } else if (mode == 3) {
        auto       f           = a.faces_[0].value();
        const auto ring        = f.loops_[0];
        const auto diag        = a.Line(a.Ends(ring[0])->x, a.Ends(ring[2])->x).value();
        a.faces_[0]->loops_[0] = {
            ring[0], ring[1], {diag, false}
        };
        f.loops_[0] = {
            ring[2], ring[3], {diag, true}
        };
        a.faces_.push_back(std::move(f));
        traces.push_back({{{Kind::FACE, 0}}, Change::MODIFIED});
    } else if (mode == 4) {
        const auto pair = a.edges_[0].vertices_;
        const auto id   = a.Line(pair.x, pair.y).value();
        a.Piece(id, 0);
        for (auto& f : a.faces_) {
            for (auto& u : f->loops_[0]) {
                if (u.edge_ == 0) {
                    u = {id, u.forward_};
                }
            }
        }
    } else if (mode == 5) {
        auto& f        = a.faces_[0].value();
        f.plane_.dv_   = -f.plane_.dv_;
        f.natural_out_ = false;
        f.domain_.reset();
        for (auto& u : f.loops_[0]) {
            u.given_.reset();
        }
    } else if (mode == 6 || mode == 12) {
        for (auto& edge : a.edges_) {
            edge.source_.reset();
        }
        if (mode == 12) {
            traces[0] = {
                {{Kind::FACE, 2}, {Kind::FACE, 1}, {Kind::FACE, 1}},
                Change::MERGED
            };
            traces[3] = {
                {{Kind::PROFILE, 4}, {Kind::CAP, 1}},
                Change::GENERATED
            };
            traces[4] = {
                {{Kind::OFFSET, 1}, {Kind::EDGE, 2}},
                Change::GENERATED
            };
        }
    } else if (mode == 7) {
        traces[0].origins_[0].index_ = 999;
    } else if (mode == 8) {
        traces.pop_back();
    } else if (mode == 9) {
        a.faces_[0].reset();
    } else if (mode == 10) {
        a.faces_[0]->loops_[0][0].edge_ = 999;
    } else if (mode == 11) {
        const auto extra = a.Vertex({100., 200., 300.}).value();
        Require(a.Line(0, extra).has_value(), "unused edge");
        traces.push_back({});
        a.faces_[0]->domain_ = std::array{glm::dvec2(-1024.), glm::dvec2(1024.)};
    } else if (mode == 13) {
        for (auto& p : a.vertices_) {
            p *= 2.;
        }
        for (auto& f : a.faces_) {
            f->plane_.origin_ *= 2.;
            f->plane_.du_ *= 2.;
            f->plane_.dv_ *= 2.;
        }
    } else if (mode == 14) {
        SplitEdge(a);
    }
}

/**
 * @brief Returns exact binary64 bits, treating the two zero representations alike.
 * @param value Finite model coordinate.
 * @return Unsigned bits.
 */
std::uint64_t Bits(double value) {
    return std::bit_cast<std::uint64_t>(value == 0. ? 0. : value);
}

/**
 * @brief Emits one ordered list of face origins.
 * @param origins Result face or meeting side.
 */
void Origins(std::span<const AssemblyOrigin> origins) {
    std::cout << ' ' << origins.size();
    for (const auto origin : origins) {
        std::cout << ' ' << static_cast<unsigned>(origin.kind_) << ' ' << origin.index_;
    }
}

/**
 * @brief Emits checked topology and history as integers to compare without rounding.
 * @param result Canonical result and maps.
 */
void Emit(const AssembledBody& result) {
    const auto& shell = result.body_.Native().Shell();
    std::cout << " ok";
    for (const auto id : result.faces_) {
        std::cout << ' ' << (id ? static_cast<int>(*id) : -1);
    }
    for (const auto id : result.edges_) {
        std::cout << ' ' << id;
    }
    for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
        const auto p = shell.vertices_[i];
        std::cout << ' ' << Bits(p.x) << ' ' << Bits(p.y) << ' ' << Bits(p.z) << ' '
                  << Bits(*result.body_.VertexTolerance(i));
    }
    for (const auto pair : shell.edges_) {
        std::cout << ' ' << shell.uses_[pair.x].vertex_ << ' ' << shell.uses_[pair.y].vertex_;
    }
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        std::cout << ' ' << result.natural_out_[i];
        for (const auto point : result.domains_[i]) {
            std::cout << ' ' << Bits(point.x) << ' ' << Bits(point.y);
        }
        const auto& loop = shell.loops_[shell.faces_[i].first_];
        std::cout << ' ' << loop.size_;
        for (std::uint32_t j = 0; j < loop.size_; ++j) {
            const auto  k   = loop.first_ + j;
            const auto& use = shell.uses_[k];
            std::cout << ' ' << use.edge_ << ' ' << (shell.edges_[use.edge_].x == k) << ' '
                      << Bits(use.uv_.x) << ' ' << Bits(use.uv_.y);
        }
    }
    std::cout << ' ' << result.history_.has_value();
    if (result.history_) {
        for (const auto& f : result.history_->faces_) {
            std::cout << ' ' << static_cast<unsigned>(f.change_);
            Origins(f.origins_);
        }
        for (const auto& e : result.history_->edges_) {
            std::cout << ' ' << e.faces_.x << ' ' << e.faces_.y << ' ' << e.pieces_.size();
            for (const auto id : e.pieces_) {
                std::cout << ' ' << id;
            }
            Origins(e.meeting_[0]);
            Origins(e.meeting_[1]);
        }
    }
    std::cout << '\n';
}

/**
 * @brief Requires two through holes, unmodified supports and rejection of damaged input.
 */
void Independent() {
    Region section;
    section.outer_ = {
        { 0.,  0.},
        {12.,  0.},
        {12., 10.},
        { 0., 10.}
    };
    section.holes_ = {
        {{1., 1.}, {2., 1.}, {2., 2.}, {1., 2.}},
        {{6., 5.}, {9., 5.}, {9., 7.}, {6., 7.}}
    };
    const auto solid    = HeldKernel::Hold(Extrude(section, 2.)).value();
    const auto initial  = BodyAssembly::FromRecord(solid.Export()).value();
    auto       edit     = initial;
    const auto restored = HeldKernel::Assemble(edit);
    Require(
        restored && !restored->history_ && restored->body_.Native().Shell().IsClosedManifold() &&
            std::abs(restored->body_.Native().Volume() - 226.) < 1.e-12,
        "two through holes");
    const auto& shell = restored->body_.Native().Shell();
    Require(restored->vertices_.size() == shell.vertices_.size(), "vertex numbering");
    for (std::size_t i = 0; i < restored->vertices_.size(); ++i) {
        Require(shell.vertices_[i] == initial.vertices_[restored->vertices_[i]], "vertex identity");
    }
    for (auto& face : edit.faces_) {
        for (auto& ring : face->loops_) {
            BodyAssembly::Reverse(ring);
            BodyAssembly::Reverse(ring);
            for (auto& u : ring) {
                u.given_.reset();
            }
        }
    }
    const auto projected = HeldKernel::Assemble(edit);
    Require(
        projected && projected->body_.Native().Check().status_ == CheckStatus::SUCCESS,
        "hole projections");
    Require(
        !edit.Line(0, 0) && !edit.Line(0, UINT32_MAX) &&
            !edit.Vertex(glm::dvec3(std::numeric_limits<double>::infinity())),
        "bad line or point");
    edit.edges_[0].vertices_.x = UINT32_MAX;
    Require(!HeldKernel::Assemble(edit), "vertex bounds");
    edit = initial;
    edit.faces_[0]->loops_[0][0].given_->front().x += 1.;
    Require(!HeldKernel::Assemble(edit), "stale trim");
    edit = initial;
    edit.faces_.push_back(initial.faces_.front());
    Require(!HeldKernel::Assemble(edit), "third use");
    edit = initial;
    edit.faces_[0]->loops_[0].clear();
    Require(!HeldKernel::Assemble(edit), "empty loop");
    edit                       = initial;
    edit.faces_[0]->plane_.dv_ = edit.faces_[0]->plane_.du_;
    Require(!HeldKernel::Assemble(edit), "singular plane");
    const auto curved = HeldKernel::Hold(Cylinder(1., 3.)).value();
    Require(!BodyAssembly::FromRecord(curved.Export()), "unsupported support");
    const CancelToken token;
    const WorkScope   scope(token);
    token.Cancel();
    Require(!HeldKernel::Assemble(initial) && !BodyAssembly::FromRecord(solid.Export()), "cancel");
}

/**
 * @brief Checks native box operations and independent mass invariants.
 * @param folder Directory populated by the fixed Rust reference.
 */
void Exchange(const std::filesystem::path& folder) {
    for (int i = 0; i < 32; ++i) {
        std::ifstream    input(folder / std::to_string(i), std::ios::binary);
        const StoredBody entry{
            std::string(StoredBody::Version()),
            std::string(std::istreambuf_iterator<char>(input), {})};
        const auto source = HeldKernel::Restore(entry);
        Require(source.has_value(), "fixture");
        const auto initial = BodyAssembly::FromRecord(source->Export()).value();
        for (int mode = 0; mode < 16; ++mode) {
            auto   working = initial;
            Traces traces;
            Edit(working, traces, mode);
            const auto result = mode == 15 ? HeldKernel::Assemble(working)
                                           : HeldKernel::Assemble(working, &*source, traces);
            std::cout << i << ' ' << mode;
            if (!result) {
                Require(mode == 8 || mode == 9 || mode == 10, "unexpected local rejection");
                std::cout << " rejected\n";
                continue;
            }
            Require(mode != 8 && mode != 9 && mode != 10, "invalid acceptance");
            const auto& body = result->body_.Native();
            Require(
                body.Shell().IsClosedManifold() && body.Check().status_ == CheckStatus::SUCCESS,
                "inspection");
            const auto expected = source->Native().Volume() * (mode == 13 ? 8. : 1.);
            Require(std::abs(body.Volume() - expected) <= 1.e-11 * std::max(1., expected), "mass");
            Emit(*result);
        }
        const auto retained = source->Store();
        Require(retained && retained->bytes_ == entry.bytes_, "mutated original");
    }
}

}

/**
 * @brief Executes the complete native corpus regardless of assertion mode.
 * @param argc Argument count.
 * @param argv Executable and temporary fixture directory.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    try {
        Independent();
        Exchange(argv[1]);
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
