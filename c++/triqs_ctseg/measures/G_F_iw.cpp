// Copyright (c) 2026--present, The Simons Foundation
// This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
// SPDX-License-Identifier: GPL-3.0-or-later
// See LICENSE in the root of this distribution for details.

#ifdef TRIQS_WITH_NFFT

#include <algorithm>
#include "./G_F_iw.hpp"
#include "./G_F_tau.hpp"
#include "../logs.hpp"

namespace triqs_ctseg::measures {

  G_F_iw::G_F_iw(params_t const &p, work_data_t const &wdata, configuration_t const &config, results_t &results)
     : wdata{wdata}, config{config}, results{results}, buf_G(p.gf_struct.size()), buf_F(p.gf_struct.size()) {

    beta         = p.beta;
    measure_F_iw = p.measure_F_iw and wdata.rot_inv;

    // Window: n in [-n_iw, n_iw). By default it covers the chi3 DLR2D mesh and the DLR nodes, symmetrized or not.
    long n_iw = p.n_iw_G;
    if (n_iw <= 0) {
      long max_n = triqs::mesh::dlr2d_imfreq{beta, p.dlr_wmax, p.dlr_eps, triqs::mesh::PH, p.dlr2d_compress_grid}.max_n();
      for (bool symmetrize : {false, true})
        for (auto const &nu : triqs::mesh::dlr_imfreq{beta, Fermion, p.dlr_wmax, p.dlr_eps, symmetrize})
          max_n = std::max({max_n, nu.value().n, -nu.value().n - 1});
      n_iw = max_n + 1;
    }

    auto mesh = triqs::mesh::imfreq{beta, Fermion, n_iw};
    G_iw      = block_gf<imfreq>{mesh, p.gf_struct};
    F_iw      = block_gf<imfreq>{mesh, p.gf_struct};
    G_iw()    = 0;
    F_iw()    = 0;

    // Type 1 NFFT buffers on the window, accumulating (+=) into G_iw and F_iw
    for (auto const &[bl, bl_struct] : itertools::enumerate(p.gf_struct)) {
      auto &[bl_name, bl_size] = bl_struct;
      buf_G(bl)                = nda::array<triqs::utility::nfft::buffer_t<1>, 2>(bl_size, bl_size);
      buf_F(bl)                = nda::array<triqs::utility::nfft::buffer_t<1>, 2>(bl_size, bl_size);
      for (int a = 0; a < bl_size; ++a)
        for (int b = 0; b < bl_size; ++b) {
          buf_G(bl)(a, b) = triqs::utility::nfft::buffer_t<1>{slice_target_to_scalar(G_iw[bl], a, b).data(), p.nfft_buf_size, beta, p.nfft_tol};
          if (measure_F_iw)
            buf_F(bl)(a, b) =
               triqs::utility::nfft::buffer_t<1>{slice_target_to_scalar(F_iw[bl], a, b).data(), p.nfft_buf_size, beta, p.nfft_tol};
        }
    }
  }

  // -------------------------------------

  void G_F_iw::accumulate(double s) {

    LOG("\n =================== MEASURE G(i nu) ================ \n");

    Z += s;

    // The values of G_F_tau, transformed at dtau = y - x in [0, beta) instead of binned:
    // G(i nu) = -1/(beta Z) sum s M^-1_yx exp(i nu dtau), with the sign of the beta-antiperiodicity
    for (auto [bl_idx, det] : itertools::enumerate(wdata.dets)) {
      long N = det.size();
      for (long id_y : range(N)) {
        auto y        = det.get_y(id_y);
        double f_fact = measure_F_iw ? F_prefactor(wdata, config, bl_idx, y) : 0;
        for (long id_x : range(N)) {
          auto x    = det.get_x(id_x);
          auto val  = (y.first >= x.first ? s : -s) * det.inverse_matrix(id_y, id_x);
          auto dtau = double(y.first - x.first);
          buf_G(bl_idx)(y.second, x.second).push_back({dtau}, val);
          if (measure_F_iw) buf_F(bl_idx)(y.second, x.second).push_back({dtau}, val * f_fact);
        }
      }
    }
  }

  // -------------------------------------

  void G_F_iw::collect_results(mpi::communicator const &c) {

    for (auto &buf_block : buf_G)
      for (auto &buf : buf_block) buf.flush();
    if (measure_F_iw)
      for (auto &buf_block : buf_F)
        for (auto &buf : buf_block) buf.flush();

    Z = mpi::all_reduce(Z, c);

    G_iw         = mpi::all_reduce(G_iw, c);
    G_iw         = G_iw / (-beta * Z);
    results.G_iw = std::move(G_iw);

    if (measure_F_iw) {
      F_iw         = mpi::all_reduce(F_iw, c);
      F_iw         = F_iw / (-beta * Z);
      results.F_iw = std::move(F_iw);
    }
  }

} // namespace triqs_ctseg::measures

#endif // TRIQS_WITH_NFFT
