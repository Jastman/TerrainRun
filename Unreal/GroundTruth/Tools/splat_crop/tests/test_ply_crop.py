import unittest

import numpy as np

import ply_crop as pc


class ReorientTest(unittest.TestCase):
    def test_rotation_matches_matrix_conjugation(self):
        rng = np.random.default_rng(1)
        q = rng.normal(size=(20, 4))
        q /= np.linalg.norm(q, axis=1, keepdims=True)
        for key, M in pc.UP_MATRICES.items():
            self.assertAlmostEqual(np.linalg.det(M), 1.0)
            _, q2, s2 = pc.reorient(np.zeros((20, 3)), q, np.zeros((20, 3)), M, 2.0)
            for a, b in zip(q, q2):
                want = M @ pc.quat_to_mat(a)  # covariance R S S R^T -> M R (local scale axes stay)
                np.testing.assert_allclose(pc.quat_to_mat(b), want, atol=1e-9, err_msg=key)
            np.testing.assert_allclose(s2, np.log(2.0))

    def test_positions_up_axis(self):
        M = pc.UP_MATRICES["-y"]
        p, _, _ = pc.reorient(np.array([[1.0, -3.0, 2.0]]), np.array([[1.0, 0, 0, 0]]), np.zeros((1, 3)), M, 10.0)
        np.testing.assert_allclose(p[0], [10.0, 20.0, 30.0])  # east=x, north=z, up=-y


if __name__ == "__main__":
    unittest.main()
