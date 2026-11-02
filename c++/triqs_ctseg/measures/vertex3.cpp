// Copyright (c) 2026--present, The Simons Foundation
// This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
// SPDX-License-Identifier: GPL-3.0-or-later
// See LICENSE in the root of this distribution for details.

#ifdef TRIQS_WITH_NFFT

#include <algorithm>
#include "./vertex3.hpp"
#include "../logs.hpp"

namespace triqs_ctseg::measures {

  namespace {
    // the leg sign s of a color: up = 0 -> +1, dn = 1 -> -1
    double spin(int color) { return color == 0 ? 1.0 : -1.0; }

    // A scalar kernel (D0[0,0] +- D0[0,1]) / 2 on the bosonic tau mesh of g
    gf<imtime, scalar_valued> half_comb(gf<imtime> const &g, double sign) {
      auto out   = gf<imtime, scalar_valued>{g.mesh()};
      out.data() = (g.data()(range::all, 0, 0) + sign * g.data()(range::all, 0, 1)) / 2;
      return out;
    }

    double rval(gf<imtime, scalar_valued> const &g, double tau) { return real(g(tau)); }
  } // namespace

  vertex3::vertex3(params_t const &p, work_data_t const &wdata, configuration_t const &config, results_t &results)
     : wdata{wdata}, config{config}, results{results} {

    beta        = p.beta;
    su2         = wdata.has_Jperp;
    store_terms = p.measure_vertex3_terms;

    ALWAYS_EXPECTS((p.gf_struct.size() == 2 and p.gf_struct[0].second == 1 and p.gf_struct[1].second == 1),
                   "measure_vertex3: needs a single orbital with gf_struct [(up, 1), (dn, 1)]");
    ALWAYS_EXPECTS((not su2 or wdata.rot_inv),
                   "measure_vertex3 with Jperp needs a rotationally invariant spin interaction (D0 zz part = Jperp / 4)");

    // ............ kernels
    auto const &D0 = wdata.D0t;
    D_ch           = half_comb(D0, +1);
    D_zz           = half_comb(D0, -1);
    if (wdata.has_Dt) {
      Kp_ch   = half_comb(wdata.Kprime, +1);
      Kp_zz   = half_comb(wdata.Kprime, -1);
      long nl = Kp_ch.mesh().size() - 1;
      jump_ch = real(Kp_ch.data()(nl) - Kp_ch.data()(0));
      jump_zz = real(Kp_zz.data()(nl) - Kp_zz.data()(0));
      // ctseg renormalized U by -2 K'(0) (work_data.cpp)
      U_bare = wdata.U(0, 1) + 2 * real(wdata.Kprime.data()(0, 0, 1));
    } else {
      Kp_ch = gf<imtime, scalar_valued>{D0.mesh()};
      Kp_ch() = 0;
      Kp_zz   = Kp_ch;
      U_bare  = wdata.U(0, 1);
    }
    J = gf<imtime, scalar_valued>{D0.mesh()};
    J() = 0;
    if (su2) J.data() = wdata.Jperp.data()(range::all, 0, 0);

    // ............ chi3 mesh, targets (-nu1, nu2) as in measures/chi3, window and bosonic mesh
    mesh = triqs::mesh::dlr2d_imfreq{beta, p.dlr_wmax, p.dlr_eps, triqs::mesh::PH, p.dlr2d_compress_grid};
    long max_n = 0, max_m = 0;
    target_mf.reserve(mesh.size());
    for (auto mp : mesh) {
      auto [nu1, nu2] = mp.value();
      target_mf.push_back({-nu1, nu2});
      max_n = std::max({max_n, nu1.n, -nu1.n - 1, nu2.n, -nu2.n - 1});
      max_m = std::max(max_m, std::abs(nu2.n - nu1.n));
    }
    n_win   = max_n + 1;
    nw_mesh = triqs::mesh::imfreq{beta, Boson, max_m + 1};

    // ............ 2D buffers (the gfs they write into are allocated first and never resized)
    M_dens.resize(2);
    M_line.resize(2);
    for (int bl : range(2)) {
      for (int t : range(n_dens)) M_dens[bl].emplace_back(mesh);
      for (int t : range(n_line)) M_line[bl].emplace_back(mesh);
    }
    buf_dens.resize(2);
    buf_line.resize(2);
    for (int bl : range(2)) {
      buf_dens[bl].reserve(n_dens);
      buf_line[bl].reserve(n_line);
      for (int t : range(n_dens)) buf_dens[bl].emplace_back(M_dens[bl][t].data(), target_mf, p.nfft_buf_size, p.nfft_tol);
      if (su2)
        for (int t : range(n_line)) buf_line[bl].emplace_back(M_line[bl][t].data(), target_mf, p.nfft_buf_size, p.nfft_tol);
    }
    for (auto &a : acc)
      for (auto &g : a) {
        g   = gf<dlr2d_imfreq, scalar_valued>{mesh};
        g() = 0;
      }

    // ............ G, F on the window
    auto wmesh = triqs::mesh::imfreq{beta, Fermion, n_win};
    for (int bl : range(2)) {
      G_w.emplace_back(wmesh);
      F_w.emplace_back(wmesh);
      G_w[bl]() = 0;
      F_w[bl]() = 0;
    }
    buf_G.reserve(2);
    buf_F.reserve(2);
    for (int bl : range(2)) {
      buf_G.emplace_back(G_w[bl].data(), p.nfft_buf_size, beta, p.nfft_tol);
      buf_F.emplace_back(F_w[bl].data(), p.nfft_buf_size, beta, p.nfft_tol);
    }

    // ............ density factors
    nw.resize(2, gf<imfreq, scalar_valued>{nw_mesh});
    for (auto &row : nn)
      for (auto &g : row) {
        g   = gf<imfreq, scalar_valued>{nw_mesh};
        g() = 0;
      }
  }

  // -------------------------------------

  // phi^ch(tau) = int D_ch rho (X = 0) or phi^z(tau) = int D_zz n^z (X = 1) at an operator of color `color` at tau, from the
  // segment overlaps with K'. K' jumps by K'(beta^-) - K'(0^+) at 0: an other-color segment through tau and, at a c time, the own
  // segment ending at tau, need that jump added; at a c^dag time the own segment starts at tau and needs nothing.
  double vertex3::phi(int X, tau_t const &tau, int color, bool is_c) const {
    if (not wdata.has_Dt) return 0;
    auto const &Kp = (X == 0 ? Kp_ch : Kp_zz);
    double jump    = (X == 0 ? jump_ch : jump_zz);
    double r       = 0;
    for (int c : range(2)) {
      double w = (X == 0 ? 1.0 : spin(c));
      for (auto const &seg : config.seglists[c]) r += w * (rval(Kp, double(seg.tau_c - tau)) - rval(Kp, double(seg.tau_cdag - tau)));
      if (c != color)
        r += w * n_tau(tau, config.seglists[c]) * jump;
      else if (is_c)
        r += w * jump;
    }
    return r;
  }

  // -------------------------------------

  void vertex3::accumulate(double s) {

    LOG("\n ============ MEASURE VERTEX3 ============ \n");

    Z += s;

    // ............ density factors nw[col](w) = int e^{i w tau} n~_col(tau), as in measures/chi3
    for (int col : range(2)) {
      nw[col]()            = 0;
      nw[col][nw_mesh(0)] = -beta;
      for (auto const &seg : config.seglists[col]) {
        double tau_c = double(seg.tau_c), tau_cdag = double(seg.tau_cdag);
        nw[col][nw_mesh(0)] += double(seg.length());
        for (auto const &w : nw_mesh) {
          if (w.n == 0) continue;
          nw[col][w] += (std::exp(w.value() * tau_c) - std::exp(w.value() * tau_cdag)) / w.value();
        }
      }
    }
    for (int a : range(2)) {
      n0[a] += s * real(nw[a][nw_mesh(0)]);
      for (int b : range(2))
        for (auto const &w : nw_mesh) nn[a][b][w] += s * nw[a][w] * nw[b][-w.value()];
    }

    // ............ Jperp lines: (t_+, t_-, Jperp(t_+ - t_-))
    struct line_t {
      tau_t tp, tm;
      double J;
    };
    std::vector<line_t> lines;
    if (su2)
      for (auto const &l : config.Jperp_list) lines.push_back({l.tau_Splus, l.tau_Sminus, rval(J, double(l.tau_Splus - l.tau_Sminus))});

    for (int bl : range(2)) {
      for (auto &m : M_dens[bl]) m() = 0;
      for (auto &m : M_line[bl]) m() = 0;

      auto const &det = wdata.dets[bl];
      long N          = det.size();
      double S        = spin(bl);

      // weights at the c times (y, nu2) and the c^dag times (x, nu1)
      std::vector<double> Wc(N), Zc(N), Wd(N), Zd(N);
      for (long j : range(N)) {
        auto y = det.get_y(j).first;
        Wc[j]  = Ssc(y, bl, true);
        Zc[j]  = phi(1, y, bl, true);
      }
      for (long i : range(N)) {
        auto x = det.get_x(i).first;
        Wd[i]  = Ssc(x, bl, false);
        Zd[i]  = phi(1, x, bl, false);
      }

      for (long i : range(N)) {
        auto x = det.get_x(i).first; // c^dag
        for (long j : range(N)) {
          auto y      = det.get_y(j).first; // c
          double Mij  = det.inverse_matrix(j, i);
          double dcd  = double(y - x);
          double Dch  = rval(D_ch, dcd), Dzz = rval(D_zz, dcd);
          double wc   = Wc[j], zc = Zc[j], wd = Wd[i], zd = Zd[i];
          std::array<double, 2> pt{double(x), double(y)};

          // G and F (as measures/G_F_iw; F with the one-leg weight of q)
          double val = (y >= x ? s : -s) * Mij;
          buf_G[bl].push_back({dcd}, val);
          buf_F[bl].push_back({dcd}, val * (wc + (su2 ? 3 : 1) * S * zc));

          std::array<double, n_dens> w{};
          w[0] = 1;
          if (su2) {
            // <phi^-|phi^+>: contraction - Jperp(t_c - t_cd) / 2, and each line reattached to the leg times
            double Tp = -0.5 * rval(J, dcd);
            for (auto const &l : lines) Tp -= 0.5 * rval(J, double(y - l.tm)) * rval(J, double(x - l.tp)) / l.J;
            w[1] = wc + 3 * S * zc;
            w[2] = wd + 3 * S * zd;
            w[3] = (wc * wd - Dch) + 3 * S * (zc * wd + wc * zd) + 3 * (zc * zd - Dzz) - 3 * S * Tp;
            w[4] = S * wc + zc;
            w[5] = S * wd + zd;
            w[6] = S * (wc * wd - Dch) + zc * wd + wc * zd + 3 * S * (zc * zd - Dzz) + (1 - 2 * S) * Tp;
          } else {
            double qc = wc + S * zc, qd = wd + S * zd;
            w[1]      = qc;
            w[2]      = qd;
            w[3]      = qc * qd - Dch - Dzz;
            w[4]      = S * qc;
            w[5]      = S * qd;
            w[6]      = S * (qc * qd - Dch - Dzz);
          }
          for (int t : range(n_dens)) buf_dens[bl][t].push_back(pt, Mij * w[t]);

          // insertion n^- at the line's s^- time: shift both times by t_-, folding into [0, beta) with the fermionic sign
          for (auto const &l : lines) {
            double sgn = (x >= l.tm ? 1.0 : -1.0) * (y >= l.tm ? 1.0 : -1.0);
            double ac  = -2 * rval(J, double(y - l.tp)) / l.J;
            double ad  = -2 * rval(J, double(x - l.tp)) / l.J;
            std::array<double, 2> ps{double(x - l.tm), double(y - l.tm)};
            buf_line[bl][0].push_back(ps, sgn * Mij * S * ac);
            buf_line[bl][1].push_back(ps, -sgn * Mij * S * ad);
            buf_line[bl][2].push_back(ps, sgn * Mij * S * (ac * wd - ad * wc));
          }
        }
      }
      for (auto &b : buf_dens[bl]) b.flush();
      for (auto &b : buf_line[bl]) b.flush();

      // projections: X^eta += -s 1/2 [M_X(-nu1, nu2) ins^eta(-Omega) + M_X,line], ins^ch = n~_up + n~_dn, ins^sp = n~_up - n~_dn
      for (auto mp : mesh) {
        auto [nu1, nu2] = mp.value();
        auto mOm        = nu1 - nu2;
        dcomplex ins_ch = nw[0][mOm] + nw[1][mOm], ins_sp = nw[0][mOm] - nw[1][mOm];
        auto Md         = [&](int t) { return M_dens[bl][t][mp]; };
        auto Ml         = [&](int t) { return su2 ? M_line[bl][t][mp] : dcomplex{0}; };
        double h        = -0.5 * s;
        acc[0][0][mp] += h * Md(0) * ins_ch;
        acc[0][1][mp] += h * Md(1) * ins_ch;
        acc[0][2][mp] += h * Md(2) * ins_ch;
        acc[0][3][mp] += h * Md(3) * ins_ch;
        acc[1][0][mp] += h * S * Md(0) * ins_sp;
        acc[1][1][mp] += h * (Md(4) * ins_sp + Ml(0));
        acc[1][2][mp] += h * (Md(5) * ins_sp + Ml(1));
        acc[1][3][mp] += h * (Md(6) * ins_sp + Ml(2));
      }
    }
  }

  // -------------------------------------

  void vertex3::collect_results(mpi::communicator const &c) {

    for (auto &b : buf_G) b.flush();
    for (auto &b : buf_F) b.flush();

    Z = mpi::all_reduce(Z, c);
    auto reduce = [&](auto &g, double norm) {
      g = mpi::all_reduce(g, c);
      g = g / norm;
    };
    for (auto &a : acc)
      for (auto &g : a) reduce(g, Z * beta);
    for (int bl : range(2)) {
      reduce(G_w[bl], -beta * Z);
      reduce(F_w[bl], -beta * Z);
    }
    for (auto &row : nn)
      for (auto &g : row) reduce(g, Z * beta);
    std::array<double, 2> nb{}; // <n~_b>
    for (int b : range(2)) nb[b] = mpi::all_reduce(n0[b], c) / (Z * beta);

    // D_ch, D_zz at the bosonic frequencies (trapezoid on the D0 tau mesh)
    auto Dw = std::array<gf<imfreq, scalar_valued>, 2>{gf<imfreq, scalar_valued>{nw_mesh}, gf<imfreq, scalar_valued>{nw_mesh}};
    for (int X : range(2)) {
      auto const &D = (X == 0 ? D_ch : D_zz);
      long nt       = D.mesh().size();
      double dt     = beta / (nt - 1);
      for (auto const &w : nw_mesh) {
        dcomplex r = 0;
        for (long k = 0; k < nt; ++k) r += (k == 0 or k == nt - 1 ? 0.5 : 1.0) * std::exp(w.value() * (k * dt)) * D.data()(k);
        Dw[X][w] = r * dt;
      }
    }

    auto Sigma = [&](auto const &nu) { return (F_w[0][nu] + F_w[1][nu]) / (G_w[0][nu] + G_w[1][nu]); };

    std::array<gf<dlr2d_imfreq, scalar_valued>, 2> Lambda;
    for (int e : range(2)) {
      std::array<double, 2> sg{1.0, e == 0 ? 1.0 : -1.0};
      double U_static = (e == 0 ? 0.5 : -0.5) * U_bare;
      double nbar     = (e == 0 ? nb[0] + nb[1] : 0.0); // the delta term survives the projection only for charge
      Lambda[e]       = gf<dlr2d_imfreq, scalar_valued>{mesh};
      for (auto mp : mesh) {
        auto [nu1, nu2] = mp.value();
        auto Om         = nu2 - nu1;
        bool zero       = (Om.n == 0);
        dcomplex C = 0, chi = 0;
        for (int a : range(2))
          for (int b : range(2)) {
            C += 0.5 * sg[a] * sg[b] * (nn[a][b][Om] + (zero ? beta * nb[b] : 0.0));
            chi += sg[a] * sg[b] * nn[a][b][Om];
          }
        double ne = sg[0] * nb[0] + sg[1] * nb[1];
        if (zero) chi -= beta * ne * ne;
        dcomplex Ut   = U_static + Dw[e][Om];
        dcomplex S1   = Sigma(nu1), S2 = Sigma(nu2);
        dcomplex A    = acc[e][3][mp] + 2.0 * Ut * C - 1.0 - S1 * acc[e][1][mp] - S2 * acc[e][2][mp] + S1 * S2 * acc[e][0][mp]
           - (nu1.n == nu2.n ? beta * nbar * S1 : 0.0);
        Lambda[e][mp] = -A / (1.0 - Ut * chi);
      }
    }
    results.Lambda_ch = std::move(Lambda[0]);
    results.Lambda_sp = std::move(Lambda[1]);

    if (store_terms) {
      std::map<std::string, gf<dlr2d_imfreq, scalar_valued>> terms;
      std::array<std::string, 2> ch{"ch", "sp"};
      std::array<std::string, 4> nm{"chi3", "eta", "etabar", "zeta"};
      for (int e : range(2))
        for (int k : range(4)) terms[nm[k] + "_" + ch[e]] = acc[e][k];
      results.vertex3_terms = std::move(terms);
    }
  }

} // namespace triqs_ctseg::measures

#endif // TRIQS_WITH_NFFT
