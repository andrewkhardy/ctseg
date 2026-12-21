// Copyright (c) 2022--present, The Simons Foundation
// Copyright (c) 2022--present, Max Planck Institute for Polymer Research, Mainz, Germany
// This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
// SPDX-License-Identifier: GPL-3.0-or-later
// See LICENSE in the root of this distribution for details.

#pragma once
#include <optional>
#include <triqs/stat/histograms.hpp>
#include <triqs/gfs.hpp>

using namespace triqs::gfs;

namespace triqs_ctseg {

  /// Container for all results accumulated by the CTQMC simulation.
  struct results_t {

    /// Single-particle Green's function \f$ G(\tau) \f$.
    block_gf<imtime> G_tau;

    /// Self-energy improved estimator \f$ F(\tau) \f$.
    std::optional<block_gf<imtime>> F_tau;

    /// G_tau without this rank's measurements, normalized alike: the jackknife samples of the independent ranks, from
    /// which the DLR fit measures its noise. G_tau itself on one rank.
    std::optional<block_gf<imtime>> G_tau_jack;

    /// F_tau without this rank's measurements, as G_tau_jack.
    std::optional<block_gf<imtime>> F_tau_jack;

    /// Single-particle Green's function \f$ G(i\nu) \f$, measured directly in Matsubara frequencies (NFFT).
    std::optional<block_gf<imfreq>> G_iw;

    /// Self-energy improved estimator \f$ F(i\nu) \f$, measured directly in Matsubara frequencies (NFFT).
    std::optional<block_gf<imfreq>> F_iw;

    /// Density-density time correlation function \f$ \langle n_a(\tau) n_b(0) \rangle \f$.
    std::optional<block2_gf<imtime>> nn_tau;

    /// Density-density frequency correlation function \f$ \langle n_a(i\nu) n_b(-i\nu) \rangle \f$.
    std::optional<block2_gf<dlr_imfreq>> nn_nu_dlr;

    /// Perpendicular spin-spin correlation function \f$ \langle S_x(\tau) S_x(0) \rangle \f$.
    std::optional<gf<imtime>> Sperp_tau;

    /// Density-density static correlation function \f$ \langle n_a(0) n_b(0) \rangle \f$.
    std::optional<std::map<std::pair<std::string, std::string>, nda::matrix<double>>> nn_static;

    /// Density per color, organized by blocks.
    std::optional<std::map<std::string, nda::array<double, 1>>> densities;

    /// Delta perturbation order histogram.
    std::optional<std::vector<double>> pert_order_Delta;

    /// Average Delta perturbation order.
    std::optional<double> average_order_Delta;

    /// Error bar for average Delta perturbation order.
    std::optional<double> average_order_Delta_error;

    /// Jperp perturbation order histogram.
    std::optional<std::vector<double>> pert_order_Jperp;

    /// Average Jperp perturbation order.
    std::optional<double> average_order_Jperp;

    /// Error bar for average Jperp perturbation order.
    std::optional<double> average_order_Jperp_error;

    /// State histogram.
    std::optional<nda::vector<double>> state_hist;

    /// Three-point correlation function.
    std::optional<block2_gf<prod<imfreq, imfreq>, tensor_valued<4>>> g2w;

    /// Four-point correlation function.
    std::optional<block2_gf<prod<imfreq, imfreq, imfreq>, tensor_valued<4>>> g3w;

    /// Three-point function chi3(nu1, nu2) on DLR2D fermionic mesh
    std::optional<block2_gf<dlr2d_imfreq, tensor_valued<4>>> chi3;

    /// Three-leg vertex of the charge channel on the chi3 DLR2D mesh (measure_vertex3)
    std::optional<gf<dlr2d_imfreq, scalar_valued>> Lambda_ch;

    /// Three-leg vertex of the spin channel (z component) on the chi3 DLR2D mesh (measure_vertex3)
    std::optional<gf<dlr2d_imfreq, scalar_valued>> Lambda_sp;

    /// Channel-projected chi3, eta, etabar, zeta the vertices are assembled from, keys "<name>_<ch|sp>" (measure_vertex3_terms)
    std::optional<std::map<std::string, gf<dlr2d_imfreq, scalar_valued>>> vertex3_terms;

    /// Four-point function chi4(Omega, nu, nu') on mixed bosonic-fermionic mesh
    std::optional<block2_gf<prod<imfreq, imfreq, imfreq>, tensor_valued<4>>> chi4;

    /// Auto-correlation time
    double auto_corr_time = 0.0;

    /// Number of warmup cycles actually performed
    int64_t warmup_cycles_done = 0;

    /// The length_cycle value used during accumulation (after auto-determination)
    int length_cycle_used = 0;

    /// Error bars for densities, organized by blocks.
    std::optional<std::map<std::string, nda::array<double, 1>>> densities_errors;

    /// Error bars for density-density static correlations, organized by block pairs.
    std::optional<std::map<std::pair<std::string, std::string>, nda::matrix<double>>> nn_static_errors;

    /// Error bars for state histogram.
    std::optional<nda::vector<double>> state_hist_errors;

    /// Average sign.
    double average_sign;

    /// Error bar for average sign.
    std::optional<double> average_sign_error;

    static std::string hdf5_format() { return "CTSEG_Results"; }
  };

  /// writes all containers to hdf5 file
  void h5_write(h5::group h5group, std::string subgroup_name, results_t const &c);

  /// reads all containers from hdf5 file
  void h5_read(h5::group h5group, std::string subgroup_name, results_t &c);

} // namespace triqs_ctseg
