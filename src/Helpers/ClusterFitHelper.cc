/**
 *  @file   PandoraSDK/src/Helpers/ClusterFitHelper.cc
 * 
 *  @brief  Implementation of the cluster fit helper class.
 * 
 *  $Log: $
 */

#include "Helpers/ClusterFitHelper.h"

#include "Objects/Cluster.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace pandora
{

namespace
{
    struct FitPQR
    {
        double m_p;
        double m_q;
        double m_r;
    };

    struct FitSortKey
    {
        float       m_z;
        uint32_t    m_idx;
    };

    struct OrderedFitPt
    {
        float       m_x;
        float       m_y;
        float       m_z;
        float       m_cellSize;
        float       m_layerF;
    };

    struct SinAcosEntry
    {
        uint64_t    m_cosBits = 0ULL;
        double      m_sinVal = 0.;
        uint8_t     m_valid = 0u;
    };

    struct FitCacheWay
    {
        uint64_t            m_epoch = 0ULL;
        uint64_t            m_opKey = 0ULL;
        ClusterFitResult    m_result;
        uint8_t             m_state = 0u; // 1 = SUCCESS, 2 = INVALID_PARAMETER (no reset), 3 = FAILURE (reset)
    };

    struct FitCacheSet
    {
        FitCacheWay         m_ways[2];
        uint8_t             m_nextVictim = 0u;
    };

    constexpr uint32_t FIT_CACHE_SETS = 1024u;
    constexpr uint32_t FIT_CACHE_MASK = FIT_CACHE_SETS - 1u;
    constexpr uint64_t FIT_OP_START_OR_FULL = (1ULL << 60);
    constexpr uint64_t FIT_OP_END           = (2ULL << 60);
    constexpr uint64_t FIT_OP_LAYERS        = (3ULL << 60);
    constexpr uint64_t FIT_OP_CENTROIDS     = (4ULL << 60);

    thread_local ClusterFitPointList t_fitPointList;
    thread_local std::vector<FitPQR> t_fitPQR;
    thread_local std::vector<FitSortKey> t_sortKeys;
    thread_local std::vector<OrderedFitPt> t_orderedPts;
    thread_local SinAcosEntry t_sinAcosMemo[512];
    thread_local std::vector<FitCacheSet> t_fitCache;

    inline double FastExactSinAcos(const double cosTheta)
    {
        uint64_t bits(0ULL);
        std::memcpy(&bits, &cosTheta, sizeof(double));
        const uint32_t slot(static_cast<uint32_t>((bits * 0x9E3779B97F4A7C15ULL) >> 55) & 511u);
        SinAcosEntry &entry(t_sinAcosMemo[slot]);
        if ((0u != entry.m_valid) && (entry.m_cosBits == bits))
            return entry.m_sinVal;

        const double val(std::sin(std::acos(cosTheta)));
        entry.m_cosBits = bits;
        entry.m_sinVal = val;
        entry.m_valid = 1u;
        return val;
    }

    inline uint32_t HashFitKey(const uint64_t epoch, const uint64_t opKey)
    {
        uint64_t h((epoch * 0x9E3779B97F4A7C15ULL) ^ (opKey * 0xBF58476D1CE4E5B9ULL));
        h ^= (h >> 32);
        return static_cast<uint32_t>(h) & FIT_CACHE_MASK;
    }

    inline bool LookupFitCache(const uint64_t epoch, const uint64_t opKey, ClusterFitResult &clusterFitResult, StatusCode &statusOut)
    {
        if (t_fitCache.empty())
            return false;

        const FitCacheSet &set(t_fitCache[HashFitKey(epoch, opKey)]);
        for (unsigned int w = 0u; w < 2u; ++w)
        {
            const FitCacheWay &way(set.m_ways[w]);
            if ((way.m_epoch == epoch) && (way.m_opKey == opKey))
            {
                if (1u == way.m_state)
                {
                    clusterFitResult = way.m_result;
                    statusOut = STATUS_CODE_SUCCESS;
                    return true;
                }
                if (2u == way.m_state)
                {
                    statusOut = STATUS_CODE_INVALID_PARAMETER;
                    return true;
                }
                if (3u == way.m_state)
                {
                    clusterFitResult.Reset();
                    statusOut = STATUS_CODE_FAILURE;
                    return true;
                }
            }
        }
        return false;
    }

    inline void StoreFitCache(const uint64_t epoch, const uint64_t opKey, const uint8_t state, const ClusterFitResult &clusterFitResult)
    {
        if (0u == state)
            return;

        if (t_fitCache.empty())
            t_fitCache.resize(FIT_CACHE_SETS);

        FitCacheSet &set(t_fitCache[HashFitKey(epoch, opKey)]);
        const uint8_t v(set.m_nextVictim & 1u);
        set.m_nextVictim = static_cast<uint8_t>(v ^ 1u);
        FitCacheWay &way(set.m_ways[v]);
        way.m_epoch = epoch;
        way.m_opKey = opKey;
        way.m_state = state;
        if (1u == state)
            way.m_result = clusterFitResult;
    }
}

StatusCode ClusterFitHelper::FitStart(const Cluster *const pCluster, const unsigned int maxOccupiedLayers, ClusterFitResult &clusterFitResult)
{
    if (maxOccupiedLayers < 2)
        return STATUS_CODE_INVALID_PARAMETER;

    const OrderedCaloHitList &orderedCaloHitList = pCluster->GetOrderedCaloHitList();
    const unsigned int listSize(orderedCaloHitList.size());

    if (0 == listSize)
        return STATUS_CODE_NOT_INITIALIZED;

    if (listSize < 2)
        return STATUS_CODE_OUT_OF_RANGE;

    const unsigned int effMaxLayers(std::min(maxOccupiedLayers, listSize));
    const uint64_t epoch(pCluster->GetFitCacheEpoch());
    const uint64_t opKey(FIT_OP_START_OR_FULL | static_cast<uint64_t>(effMaxLayers));
    StatusCode cachedStatus(STATUS_CODE_SUCCESS);
    if (LookupFitCache(epoch, opKey, clusterFitResult, cachedStatus))
        return cachedStatus;

    unsigned int occupiedLayerCount(0);

    t_fitPointList.clear();
    for (const OrderedCaloHitList::value_type &layerIter : orderedCaloHitList)
    {
        if (++occupiedLayerCount > effMaxLayers)
            break;

        for (const CaloHit *const pCaloHit : *layerIter.second)
        {
            t_fitPointList.emplace_back(pCaloHit);
        }
    }

    const StatusCode sc(FitPoints(t_fitPointList, clusterFitResult));
    if (STATUS_CODE_SUCCESS == sc)
        StoreFitCache(epoch, opKey, 1u, clusterFitResult);
    else if (STATUS_CODE_INVALID_PARAMETER == sc)
        StoreFitCache(epoch, opKey, 2u, clusterFitResult);
    else if (STATUS_CODE_FAILURE == sc)
        StoreFitCache(epoch, opKey, 3u, clusterFitResult);
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::FitEnd(const Cluster *const pCluster, const unsigned int maxOccupiedLayers, ClusterFitResult &clusterFitResult)
{
    if (maxOccupiedLayers < 2)
        return STATUS_CODE_INVALID_PARAMETER;

    const OrderedCaloHitList &orderedCaloHitList = pCluster->GetOrderedCaloHitList();
    const unsigned int listSize(orderedCaloHitList.size());

    if (0 == listSize)
        return STATUS_CODE_NOT_INITIALIZED;

    if (listSize < 2)
        return STATUS_CODE_OUT_OF_RANGE;

    const unsigned int effMaxLayers(std::min(maxOccupiedLayers, listSize));
    const uint64_t epoch(pCluster->GetFitCacheEpoch());
    const uint64_t opKey(FIT_OP_END | static_cast<uint64_t>(effMaxLayers));
    StatusCode cachedStatus(STATUS_CODE_SUCCESS);
    if (LookupFitCache(epoch, opKey, clusterFitResult, cachedStatus))
        return cachedStatus;

    unsigned int occupiedLayerCount(0);

    t_fitPointList.clear();
    for (OrderedCaloHitList::const_reverse_iterator iter = orderedCaloHitList.rbegin(), iterEnd = orderedCaloHitList.rend(); iter != iterEnd; ++iter)
    {
        if (++occupiedLayerCount > effMaxLayers)
            break;

        for (const CaloHit *const pCaloHit : *iter->second)
        {
            t_fitPointList.emplace_back(pCaloHit);
        }
    }

    const StatusCode sc(FitPoints(t_fitPointList, clusterFitResult));
    if (STATUS_CODE_SUCCESS == sc)
        StoreFitCache(epoch, opKey, 1u, clusterFitResult);
    else if (STATUS_CODE_INVALID_PARAMETER == sc)
        StoreFitCache(epoch, opKey, 2u, clusterFitResult);
    else if (STATUS_CODE_FAILURE == sc)
        StoreFitCache(epoch, opKey, 3u, clusterFitResult);
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::FitFullCluster(const Cluster *const pCluster, ClusterFitResult &clusterFitResult)
{
    const OrderedCaloHitList &orderedCaloHitList = pCluster->GetOrderedCaloHitList();
    const unsigned int listSize(orderedCaloHitList.size());

    if (0 == listSize)
        return STATUS_CODE_NOT_INITIALIZED;

    if (listSize < 2)
        return STATUS_CODE_OUT_OF_RANGE;

    const uint64_t epoch(pCluster->GetFitCacheEpoch());
    const uint64_t opKey(FIT_OP_START_OR_FULL | static_cast<uint64_t>(listSize));
    StatusCode cachedStatus(STATUS_CODE_SUCCESS);
    if (LookupFitCache(epoch, opKey, clusterFitResult, cachedStatus))
        return cachedStatus;

    t_fitPointList.clear();
    if (t_fitPointList.capacity() < pCluster->GetNCaloHits())
        t_fitPointList.reserve(pCluster->GetNCaloHits());

    for (const OrderedCaloHitList::value_type &layerIter : orderedCaloHitList)
    {
        for (const CaloHit *const pCaloHit : *layerIter.second)
        {
            t_fitPointList.emplace_back(pCaloHit);
        }
    }

    const StatusCode sc(FitPoints(t_fitPointList, clusterFitResult));
    if (STATUS_CODE_SUCCESS == sc)
        StoreFitCache(epoch, opKey, 1u, clusterFitResult);
    else if (STATUS_CODE_INVALID_PARAMETER == sc)
        StoreFitCache(epoch, opKey, 2u, clusterFitResult);
    else if (STATUS_CODE_FAILURE == sc)
        StoreFitCache(epoch, opKey, 3u, clusterFitResult);
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::FitLayers(const Cluster *const pCluster, const unsigned int startLayer, const unsigned int endLayer,
    ClusterFitResult &clusterFitResult)
{
    if (startLayer >= endLayer)
        return STATUS_CODE_INVALID_PARAMETER;

    const OrderedCaloHitList &orderedCaloHitList = pCluster->GetOrderedCaloHitList();
    const unsigned int listSize(orderedCaloHitList.size());

    if (0 == listSize)
        return STATUS_CODE_NOT_INITIALIZED;

    if (listSize < 2)
        return STATUS_CODE_OUT_OF_RANGE;

    const bool cacheable((startLayer <= 0x3FFFFFFFu) && (endLayer <= 0x3FFFFFFFu));
    const uint64_t epoch(pCluster->GetFitCacheEpoch());
    const uint64_t opKey(FIT_OP_LAYERS | (static_cast<uint64_t>(startLayer) << 30) | static_cast<uint64_t>(endLayer));
    if (cacheable)
    {
        StatusCode cachedStatus(STATUS_CODE_SUCCESS);
        if (LookupFitCache(epoch, opKey, clusterFitResult, cachedStatus))
            return cachedStatus;
    }

    t_fitPointList.clear();
    for (OrderedCaloHitList::const_iterator iter = orderedCaloHitList.lower_bound(startLayer), iterEnd = orderedCaloHitList.end(); iter != iterEnd; ++iter)
    {
        const unsigned int pseudoLayer(iter->first);

        if (endLayer < pseudoLayer)
            break;

        for (const CaloHit *const pCaloHit : *iter->second)
        {
            t_fitPointList.emplace_back(pCaloHit);
        }
    }

    const StatusCode sc(FitPoints(t_fitPointList, clusterFitResult));
    if (cacheable)
    {
        if (STATUS_CODE_SUCCESS == sc)
            StoreFitCache(epoch, opKey, 1u, clusterFitResult);
        else if (STATUS_CODE_INVALID_PARAMETER == sc)
            StoreFitCache(epoch, opKey, 2u, clusterFitResult);
        else if (STATUS_CODE_FAILURE == sc)
            StoreFitCache(epoch, opKey, 3u, clusterFitResult);
    }
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::FitLayerCentroids(const Cluster *const pCluster, const unsigned int startLayer, const unsigned int endLayer,
    ClusterFitResult &clusterFitResult)
{
    try
    {
        if (startLayer >= endLayer)
            return STATUS_CODE_INVALID_PARAMETER;

        const OrderedCaloHitList &orderedCaloHitList = pCluster->GetOrderedCaloHitList();
        const unsigned int listSize(orderedCaloHitList.size());

        if (0 == listSize)
            return STATUS_CODE_NOT_INITIALIZED;

        if (listSize < 2)
            return STATUS_CODE_OUT_OF_RANGE;

        const bool cacheable((startLayer <= 0x3FFFFFFFu) && (endLayer <= 0x3FFFFFFFu));
        const uint64_t epoch(pCluster->GetFitCacheEpoch());
        const uint64_t opKey(FIT_OP_CENTROIDS | (static_cast<uint64_t>(startLayer) << 30) | static_cast<uint64_t>(endLayer));
        if (cacheable)
        {
            StatusCode cachedStatus(STATUS_CODE_SUCCESS);
            if (LookupFitCache(epoch, opKey, clusterFitResult, cachedStatus))
                return cachedStatus;
        }

        t_fitPointList.clear();
        const unsigned int minReserve(std::min(listSize, endLayer - startLayer + 1u));
        if (t_fitPointList.capacity() < minReserve)
            t_fitPointList.reserve(minReserve);

        for (OrderedCaloHitList::const_iterator iter = orderedCaloHitList.lower_bound(startLayer), iterEnd = orderedCaloHitList.end(); iter != iterEnd; ++iter)
        {
            const unsigned int pseudoLayer(iter->first);

            if (endLayer < pseudoLayer)
                break;

            const unsigned int nCaloHits(iter->second->size());

            if (0 == nCaloHits)
                throw StatusCodeException(STATUS_CODE_FAILURE);

            float cellLengthScaleSum(0.f), cellEnergySum(0.f);
            CartesianVector cellNormalVectorSum(0.f, 0.f, 0.f);

            for (const CaloHit *const pCaloHit : *iter->second)
            {
                cellLengthScaleSum += pCaloHit->GetCellLengthScale();
                cellNormalVectorSum += pCaloHit->GetCellNormalVector();
                cellEnergySum += pCaloHit->GetInputEnergy();
            }

            t_fitPointList.emplace_back(pCluster->GetCentroid(pseudoLayer), cellNormalVectorSum.GetUnitVector(),
                cellLengthScaleSum / static_cast<float>(nCaloHits), cellEnergySum / static_cast<float>(nCaloHits), pseudoLayer);
        }

        const StatusCode sc(FitPoints(t_fitPointList, clusterFitResult));
        if (cacheable)
        {
            if (STATUS_CODE_SUCCESS == sc)
                StoreFitCache(epoch, opKey, 1u, clusterFitResult);
            else if (STATUS_CODE_INVALID_PARAMETER == sc)
                StoreFitCache(epoch, opKey, 2u, clusterFitResult);
            else if (STATUS_CODE_FAILURE == sc)
                StoreFitCache(epoch, opKey, 3u, clusterFitResult);
        }
        return sc;
    }
    catch (StatusCodeException &statusCodeException)
    {
        clusterFitResult.SetSuccessFlag(false);
        return statusCodeException.GetStatusCode();
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::FitPoints(ClusterFitPointList &clusterFitPointList, ClusterFitResult &clusterFitResult)
{
    const size_t nFitPoints(clusterFitPointList.size());
    if (nFitPoints < 2u)
        return STATUS_CODE_INVALID_PARAMETER;

    const ClusterFitPoint *const pts(clusterFitPointList.data());
    bool strictlySorted(true);
    bool strictlyReverse(true);

    for (size_t i = 1u; i < nFitPoints; ++i)
    {
        if (strictlySorted && !(pts[i - 1u] < pts[i]))
            strictlySorted = false;
        if (strictlyReverse && !(pts[i] < pts[i - 1u]))
            strictlyReverse = false;
        if (!strictlySorted && !strictlyReverse)
            break;
    }

    t_orderedPts.resize(nFitPoints);
    OrderedFitPt *const ord(t_orderedPts.data());
    CartesianVector positionSum(0.f, 0.f, 0.f);
    CartesianVector normalVectorSum(0.f, 0.f, 0.f);

    if (strictlySorted)
    {
        for (size_t i = 0u; i < nFitPoints; ++i)
        {
            const ClusterFitPoint &pt(pts[i]);
            const CartesianVector &pos(pt.GetPosition());
            positionSum += pos;
            normalVectorSum += pt.GetCellNormalVector();
            ord[i] = OrderedFitPt{pos.GetX(), pos.GetY(), pos.GetZ(), pt.GetCellSize(), static_cast<float>(pt.GetPseudoLayer())};
        }
    }
    else if (strictlyReverse)
    {
        for (size_t i = 0u; i < nFitPoints; ++i)
        {
            const ClusterFitPoint &pt(pts[nFitPoints - 1u - i]);
            const CartesianVector &pos(pt.GetPosition());
            positionSum += pos;
            normalVectorSum += pt.GetCellNormalVector();
            ord[i] = OrderedFitPt{pos.GetX(), pos.GetY(), pos.GetZ(), pt.GetCellSize(), static_cast<float>(pt.GetPseudoLayer())};
        }
    }
    else
    {
        t_sortKeys.resize(nFitPoints);
        FitSortKey *const keys(t_sortKeys.data());
        for (uint32_t i = 0u; i < static_cast<uint32_t>(nFitPoints); ++i)
            keys[i] = FitSortKey{pts[i].GetPosition().GetZ(), i};

        std::sort(keys, keys + nFitPoints, [pts](const FitSortKey &lhs, const FitSortKey &rhs) -> bool
        {
            constexpr float eps(std::numeric_limits<float>::epsilon());
            const float dz(rhs.m_z - lhs.m_z);
            if (std::fabs(dz) > eps)
                return (dz > eps);
            return (pts[lhs.m_idx] < pts[rhs.m_idx]);
        });

        for (size_t i = 0u; i < nFitPoints; ++i)
        {
            const ClusterFitPoint &pt(pts[keys[i].m_idx]);
            const CartesianVector &pos(pt.GetPosition());
            positionSum += pos;
            normalVectorSum += pt.GetCellNormalVector();
            ord[i] = OrderedFitPt{pos.GetX(), pos.GetY(), pos.GetZ(), pt.GetCellSize(), static_cast<float>(pt.GetPseudoLayer())};
        }
    }

    try
    {
        clusterFitResult.Reset();
        return PerformLinearFit(positionSum * (1.f / static_cast<float>(nFitPoints)), normalVectorSum.GetUnitVector(), clusterFitPointList, clusterFitResult);
    }
    catch (StatusCodeException &statusCodeException)
    {
        std::cout << "ClusterFitHelper: linear fit to cluster failed. " << std::endl;
        clusterFitResult.SetSuccessFlag(false);
        return statusCodeException.GetStatusCode();
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterFitHelper::PerformLinearFit(const CartesianVector &centralPosition, const CartesianVector &centralDirection,
    ClusterFitPointList &clusterFitPointList, ClusterFitResult &clusterFitResult)
{
    // t_orderedPts was populated in exact sorted order by FitPoints (its sole caller)
    const size_t nFitPoints(clusterFitPointList.size());
    const OrderedFitPt *const ord(t_orderedPts.data());

    double sumP(0.), sumQ(0.), sumR(0.);
    double sumPR(0.), sumQR(0.), sumRR(0.);

    const CartesianVector chosenAxis(0.f, 0.f, 1.f);
    const double cosTheta(centralDirection.GetCosOpeningAngle(chosenAxis));
    const double sinTheta(FastExactSinAcos(cosTheta));

    const CartesianVector rotationAxis((std::fabs(cosTheta) > 0.99) ? CartesianVector(1.f, 0.f, 0.f) :
        centralDirection.GetCrossProduct(chosenAxis).GetUnitVector());

    const float rx(rotationAxis.GetX());
    const float ry(rotationAxis.GetY());
    const float rz(rotationAxis.GetZ());
    const double oneMinusCos(1. - cosTheta);

    const double r00(cosTheta + rx * rx * oneMinusCos);
    const double r01(rx * ry * oneMinusCos - rz * sinTheta);
    const double r02(rx * rz * oneMinusCos + ry * sinTheta);
    const double r10(ry * rx * oneMinusCos + rz * sinTheta);
    const double r11(cosTheta + ry * ry * oneMinusCos);
    const double r12(ry * rz * oneMinusCos - rx * sinTheta);
    const double r20(rz * rx * oneMinusCos - ry * sinTheta);
    const double r21(rz * ry * oneMinusCos + rx * sinTheta);
    const double r22(cosTheta + rz * rz * oneMinusCos);

    t_fitPQR.resize(nFitPoints);
    FitPQR *const pqrData(t_fitPQR.data());
    const float cpx(centralPosition.GetX());
    const float cpy(centralPosition.GetY());
    const float cpz(centralPosition.GetZ());

    for (size_t i = 0; i < nFitPoints; ++i)
    {
        const double px(ord[i].m_x - cpx);
        const double py(ord[i].m_y - cpy);
        const double pz(ord[i].m_z - cpz);

        const double p(r00 * px + r01 * py + r02 * pz);
        const double q(r10 * px + r11 * py + r12 * pz);
        const double r(r20 * px + r21 * py + r22 * pz);

        pqrData[i] = FitPQR{p, q, r};

        sumP += p; sumQ += q; sumR += r;
        sumPR += p * r; sumQR += q * r; sumRR += r * r;
    }

    const double nPoints(static_cast<double>(nFitPoints));
    const double sumWeights(nPoints);
    const double denominatorR(sumR * sumR - sumWeights * sumRR);

    if (std::fabs(denominatorR) < std::numeric_limits<double>::epsilon())
        return STATUS_CODE_FAILURE;

    const double aP((sumR * sumP - sumWeights * sumPR) / denominatorR);
    const double bP((sumP - aP * sumR) / sumWeights);
    const double aQ((sumR * sumQ - sumWeights * sumQR) / denominatorR);
    const double bQ((sumQ - aQ * sumR) / sumWeights);

    // Extract direction and intercept
    const double magnitude(std::sqrt(1. + aP * aP + aQ * aQ));
    const double dirP(aP / magnitude), dirQ(aQ / magnitude), dirR(1. / magnitude);

    CartesianVector direction(
        static_cast<float>(r00 * dirP + r10 * dirQ + r20 * dirR),
        static_cast<float>(r01 * dirP + r11 * dirQ + r21 * dirR),
        static_cast<float>(r02 * dirP + r12 * dirQ + r22 * dirR) );

    CartesianVector intercept(centralPosition + CartesianVector(
        static_cast<float>(r00 * bP + r10 * bQ),
        static_cast<float>(r01 * bP + r11 * bQ),
        static_cast<float>(r02 * bP + r12 * bQ) ));

    // Extract radial direction cosine
    float dirCosR(direction.GetDotProduct(intercept) / intercept.GetMagnitude());

    if (0.f > dirCosR)
    {
        dirCosR = -dirCosR;
        direction = direction * -1.f;
    }

    // Now calculate something like a chi2
    double chi2_P(0.), chi2_Q(0.), rms(0.);
    double sumA(0.), sumL(0.), sumAL(0.), sumLL(0.);
    const float ix(intercept.GetX()), iy(intercept.GetY()), iz(intercept.GetZ());

    for (size_t i = 0; i < nFitPoints; ++i)
    {
        const OrderedFitPt &pt(ord[i]);
        const double p(pqrData[i].m_p);
        const double q(pqrData[i].m_q);
        const double r(pqrData[i].m_r);

        const double error(pt.m_cellSize / 3.46);
        const double chiP((p - aP * r - bP) / error);
        const double chiQ((q - aQ * r - bQ) / error);

        chi2_P += chiP * chiP;
        chi2_Q += chiQ * chiQ;

        const CartesianVector difference(pt.m_x - ix, pt.m_y - iy, pt.m_z - iz);
        rms += (direction.GetCrossProduct(difference)).GetMagnitudeSquared();

        const float a(direction.GetDotProduct(difference));
        const float l(pt.m_layerF);
        sumA += a; sumL += l; sumAL += a * l; sumLL += l * l;
    }

    const double denominatorL(sumL * sumL - nPoints * sumLL);

    if (std::fabs(denominatorL) > std::numeric_limits<double>::epsilon())
    {
        if (0. > ((sumL * sumA - nPoints * sumAL) / denominatorL))
            direction = direction * -1.f;
    }

    clusterFitResult.SetDirection(direction);
    clusterFitResult.SetIntercept(intercept);
    clusterFitResult.SetChi2(static_cast<float>((chi2_P + chi2_Q) / nPoints));
    clusterFitResult.SetRms(static_cast<float>(std::sqrt(rms / nPoints)));
    clusterFitResult.SetRadialDirectionCosine(dirCosR);
    clusterFitResult.SetSuccessFlag(true);

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------------------------------

ClusterFitPoint::ClusterFitPoint(const CaloHit *const pCaloHit) :
    m_position(pCaloHit->GetPositionVector()),
    m_cellNormalVector(pCaloHit->GetCellNormalVector()),
    m_cellSize(pCaloHit->GetCellLengthScale()),
    m_energy(pCaloHit->GetInputEnergy()),
    m_pseudoLayer(pCaloHit->GetPseudoLayer())
{
    if (m_cellSize < std::numeric_limits<float>::epsilon())
        throw StatusCodeException(STATUS_CODE_INVALID_PARAMETER);
}

//------------------------------------------------------------------------------------------------------------------------------------------

ClusterFitPoint::ClusterFitPoint(const CartesianVector &position, const CartesianVector &cellNormalVector, const float cellSize,
        const float energy, const unsigned int pseudoLayer) :
    m_position(position),
    m_cellNormalVector(cellNormalVector.GetUnitVector()),
    m_cellSize(cellSize),
    m_energy(energy),
    m_pseudoLayer(pseudoLayer)
{
    if (m_cellSize < std::numeric_limits<float>::epsilon())
        throw StatusCodeException(STATUS_CODE_INVALID_PARAMETER);
}

} // namespace pandora
