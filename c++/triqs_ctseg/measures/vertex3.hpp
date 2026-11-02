// Copyright (c) 2026--present, The Simons Foundation
// This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
// SPDX-License-Identifier: GPL-3.0-or-later
// See LICENSE in the root of this distribution for details.

#pragma once
#include "../configuration.hpp"
#include "../work_data.hpp"
#include "../results.hpp"

#ifdef TRIQS_WITH_NFFT
#include <triqs/utility/nfft/buffer.hpp>
#endif

namespace triqs_ctseg::measures {

#ifdef TRIQS_WITH_NFFT

  /**
   * The amputated three-leg vertex of the charge and z-spin channels, from improved estimators.
   *
   * Single orbital, gf_struct {up: 1, dn: 1}. For eta = ch (s_up = s_dn = 1) and sp (s_up = 1, s_dn = -1),
   *
   *   Lambda^eta(nu1, nu2) = -A^eta / (1 - U~^eta chi^eta)(Omega),   Omega = nu2 - nu1,
   *   A^eta = zeta + 2 U~ C - 1 - Sigma(nu1) eta - Sigma(nu2) etabar + Sigma(nu1) Sigma(nu2) chi3 - beta <n~^eta> Sigma(nu1) delta_{nu1 nu2},
   *
   * equal to G^-1(nu1) [chi3 - beta G <n~> delta] G^-1(nu2) / (1 - U~ chi)(Omega) with nothing divided by a measured G.
   * chi3 is the measure chi3 projected on the channel, 1/2 sum_s s_s sum_b s_b chi3[s][b] (legs s at the c time, nu2, and at
   * the c^dag time, nu1; insertion n~_b = n_b - 1); eta, etabar, zeta are chi3 with c -> q, c^dag -> q^dag, or both,
   * q = [c, H_int]; Sigma = F / G; C^eta = 1/2 sum s_s s_b int e^{i Omega tau} <n_s(tau) n~_b>; chi^eta the connected
   * susceptibility; U~^ch = U/2 + D_ch(i Omega), U~^sp = -U/2 + D_zz(i Omega), the interaction of the action for the
   * z component (D0_ab = D_ch + s_a s_b D_zz). Everything is measured in this one measure, on the same configurations.
   *
   * q splits into U n_other + phi^ch + s phi^z (phi^ch = int D_ch rho, phi^z = int D_zz n^z, reweightings by the segment
   * overlap with K') and, with Jperp, the transverse part. With Jperp (rotationally invariant: Jperp = 4 D_zz) the channel
   * projections reduce exactly (SU(2)) to zz reweightings plus terms in which a Jperp line (s^+ at t_+, s^- at t_-) is
   * reattached to the leg times or carries the insertion n^- at t_-; see triqs_trilex validation/su2_estimator/NOTES.md.
   */
  struct vertex3 {

    vertex3(params_t const &params, work_data_t const &wdata, configuration_t const &config, results_t &results);

    // uncopyable due to nfft::buffer_t
    vertex3(vertex3 const &)            = delete;
    vertex3(vertex3 &&)                 = default;
    ~vertex3()                          = default;
    vertex3 &operator=(vertex3 const &) = delete;
    vertex3 &operator=(vertex3 &&)      = delete;

    void accumulate(double s);
    void collect_results(mpi::communicator const &c);

    private:
    work_data_t const &wdata;
    configuration_t const &config;
    results_t &results;
    double beta;
    bool su2;          // Jperp present: SU(2)-reduced weights and Jperp-line terms
    bool store_terms;  // also store chi3, eta, etabar, zeta per channel (params.measure_vertex3_terms)
    double U_bare = 0; // static U n_up n_dn, before ctseg's K'(0) renormalization

    // Kernels: D_ch = (D0_upup + D0_updn)/2, D_zz = (D0_upup - D0_updn)/2, their K', Jperp
    gf<imtime, scalar_valued> D_ch, D_zz, Kp_ch, Kp_zz, J;
    double jump_ch = 0, jump_zz = 0; // K'(beta^-) - K'(0^+)

    triqs::mesh::dlr2d_imfreq mesh;
    std::vector<std::array<triqs::mesh::matsubara_freq, 2>> target_mf;

    // 2D buffers per leg block: density-insertion terms (times nw afterwards) and Jperp-line-insertion terms
    static constexpr int n_dens = 7; // chi, eta_ch, etabar_ch, zeta_ch, eta_sp, etabar_sp, zeta_sp
    static constexpr int n_line = 3; // eta_sp, etabar_sp, zeta_sp (insertion n^- at t_-)
    std::vector<std::vector<gf<dlr2d_imfreq, scalar_valued>>> M_dens, M_line;          // [block][term]
    std::vector<std::vector<triqs::utility::nfft::buffer_t<2>>> buf_dens, buf_line; // [block][term]

    // Accumulators on the mesh, per channel (0 = ch, 1 = sp): chi3, eta, etabar, zeta
    std::array<std::array<gf<dlr2d_imfreq, scalar_valued>, 4>, 2> acc;

    // G and F on the window n in [-n_win, n_win), per block (type 1 NFFT)
    long n_win = 0;
    std::vector<gf<imfreq, scalar_valued>> G_w, F_w;
    std::vector<triqs::utility::nfft::buffer_t<1>> buf_G, buf_F;

    // Density factors per color, and <n~_a(Omega) n~_b(-Omega)>, <n~_b(0)>
    triqs::mesh::imfreq nw_mesh;
    std::vector<gf<imfreq, scalar_valued>> nw;
    std::array<std::array<gf<imfreq, scalar_valued>, 2>, 2> nn;
    std::array<double, 2> n0 = {0, 0};

    double Z = 0;

    double phi(int X, tau_t const &tau, int color, bool is_c) const; // X = 0: phi^ch, 1: phi^z
    double Ssc(tau_t const &tau, int color, bool is_c) const { return U_bare * n_tau(tau, config.seglists[1 - color]) + phi(0, tau, color, is_c); }
  };

#endif // TRIQS_WITH_NFFT

} // namespace triqs_ctseg::measures
