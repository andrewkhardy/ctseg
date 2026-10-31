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

  /// G(i nu) and F(i nu) measured directly in Matsubara frequencies with NFFT, with the estimators of G_F_tau.
  ///
  /// The window has n_iw_G positive frequencies; by default it covers every fermionic frequency of the
  /// chi3 DLR2D mesh and the DLR nodes of (dlr_wmax, dlr_eps), so that no fit of G(tau) is needed.
  struct G_F_iw {

    G_F_iw(params_t const &params, work_data_t const &wdata, configuration_t const &config, results_t &results);

    // G_F_iw is uncopyable due to nfft::buffer_t
    G_F_iw(G_F_iw const &)            = delete;
    G_F_iw(G_F_iw &&)                 = default;
    ~G_F_iw()                         = default;
    G_F_iw &operator=(G_F_iw const &) = delete;
    G_F_iw &operator=(G_F_iw &&)      = delete;

    void accumulate(double s);
    void collect_results(mpi::communicator const &c);

    private:
    work_data_t const &wdata;
    configuration_t const &config;
    results_t &results;
    double beta;
    bool measure_F_iw;

    block_gf<imfreq> G_iw;
    block_gf<imfreq> F_iw;

    // NFFT buffers (type 1, the fermionic window): buf_G(bl)(a, b) accumulates into G_iw[bl](a, b)
    nda::array<nda::array<triqs::utility::nfft::buffer_t<1>, 2>, 1> buf_G, buf_F;

    double Z = 0;
  };

#endif // TRIQS_WITH_NFFT

} // namespace triqs_ctseg::measures
