/**
 * @file remesh-settings.h
 * @brief Capture per-document reconstruction parameters independently of the UI.
 */
#ifndef APP_SR3D_MODEL_REMESH_SETTINGS_H
#define APP_SR3D_MODEL_REMESH_SETTINGS_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Copy the settings into a worker before starting either reconstruction method.
 */
struct RemeshSettings {
    /**
     * @brief Default to closed-surface quadrangulation with automatic sizing.
     */
    bool voxel_ = false;
    /**
     * @brief Zero selects automatic sizing. Positive values cap the total output face count.
     */
    int limit_ = 0;
    /**
     * @brief Constrain feature chains at the given dihedral angle in degrees.
     */
    bool sharp_ = true;
    int  angle_ = 60;
    /**
     * @brief Requested cell width in millimeters and optional filling of enclosed cavities.
     */
    float spacing_ = 2.f;
    bool  fill_    = false;

    /**
     * @brief Compare parameter snapshots for declarative view reconciliation.
     * @param other Settings from the next snapshot.
     * @return Whether the settings are identical.
     */
    bool operator==(const RemeshSettings& other) const = default;
};

}

#endif
