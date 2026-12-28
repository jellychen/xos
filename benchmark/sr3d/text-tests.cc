/**
 * @file text-tests.cc
 * @brief Exercise the centered text generator and its editable project round trip.
 */
#include "app/sr3d/model/text-spec.h"
#include "app/sr3d/model/project-part.h"
#include "components/system-fonts/system-fonts.h"
#include <chrono>
#include <iostream>

int main() {
    using namespace XOS::Sr3d::Detail;
    if (XOS::SystemFonts::List().empty()) {
        std::cout << "No installed fonts, skipping geometry checks.\n";
        return 0;
    }
    auto solid = MakeTextMesh({});
    if (!solid || !solid->text_ || solid->text_->face_.empty() || solid->size_[2] != 8 ||
        solid->center_ != glm::vec3(0)) {
        return 1;
    }
    auto spec     = *solid->text_;
    spec.extrude_ = false;
    auto flat     = MakeTextMesh(spec);
    if (!flat || flat->size_[2] != 0 ||
        flat->cage_->corners_.size() >= solid->cage_->corners_.size()) {
        return 2;
    }
    spec.extrude_   = true;
    spec.content_   = "B8";
    spec.depth_     = 6;
    spec.size_      = 54;
    spec.segments_  = 10;
    spec.tolerance_ = .05f;
    spec.rim_       = 1;
    auto beveled    = MakeTextMesh(spec);
    spec.rim_       = 2;
    spec.rounds_    = 5;
    auto rounded    = MakeTextMesh(spec);
    if (!beveled || !rounded || rounded->size_[2] != 6 ||
        rounded->cage_->corners_.size() <= beveled->cage_->corners_.size()) {
        return 3;
    }
    auto path =
        std::filesystem::temp_directory_path() /
        ("sr3d-text-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sr3d");
    ProjectPart row{.cage_ = rounded->cage_, .version_ = rounded, .name_ = spec.content_};
    if (!SaveProject({row}, path)) {
        return 4;
    }
    auto opened = LoadProject(path);
    std::filesystem::remove(path);
    if (!opened || opened->size() != 1 || !opened->front().version_ ||
        !opened->front().version_->text_ || *opened->front().version_->text_ != spec ||
        opened->front().cage_->points_ != row.cage_->points_) {
        return 5;
    }
    auto edited     = *opened->front().version_->text_;
    edited.content_ = "New";
    edited.depth_   = 12;
    auto rebuilt    = MakeTextMesh(edited);
    if (!rebuilt || *rebuilt->text_ != edited || rebuilt->size_[2] != 12 ||
        *opened->front().version_->text_ != spec) {
        return 8;
    }
    edited.face_ = "sr3d-test-unavailable-font";
    if (MakeTextMesh(edited)) {
        return 9;
    }
    spec.segments_ = 17;
    if (MakeTextMesh(spec)) {
        return 6;
    }
    spec.segments_ = 16;
    spec.content_  = " ";
    if (MakeTextMesh(spec)) {
        return 7;
    }
    std::cout << solid->text_->face_ << " initial triangles " << solid->cage_->corners_.size() / 3
              << " round triangles " << rounded->cage_->corners_.size() / 3 << "\n";
}
