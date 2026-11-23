/**
 *  @file   PandoraSDK/src/Objects/OrderedCaloHitList.cc
 * 
 *  @brief  Implementation of the ordered calo hit list class.
 * 
 *  $Log: $
 */

#include "Objects/CaloHit.h"
#include "Objects/OrderedCaloHitList.h"

#include <algorithm>

namespace pandora
{

namespace
{
struct HitListPool
{
    std::vector<CaloHitList *> m_free;

    HitListPool()
    {
        m_free.reserve(4096);
    }

    ~HitListPool()
    {
        for (CaloHitList *const pList : m_free)
            delete pList;
    }

    CaloHitList *Acquire(const size_t minCap = 4u)
    {
        if (!m_free.empty())
        {
            CaloHitList *const pList(m_free.back());
            m_free.pop_back();
            if (pList->capacity() < minCap)
                pList->reserve(minCap);
            return pList;
        }
        CaloHitList *const pList(new CaloHitList);
        pList->reserve(minCap);
        return pList;
    }

    void Release(CaloHitList *const pList)
    {
        if (nullptr == pList)
            return;
        if ((m_free.size() < 65536u) && (pList->capacity() <= 4096u))
        {
            pList->clear();
            m_free.push_back(pList);
        }
        else
        {
            delete pList;
        }
    }
};

thread_local HitListPool t_hitListPool;
} // namespace

OrderedCaloHitList::OrderedCaloHitList()
{
}

//------------------------------------------------------------------------------------------------------------------------------------------

OrderedCaloHitList::OrderedCaloHitList(const OrderedCaloHitList &rhs)
{
    PANDORA_THROW_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Add(rhs));
}

//------------------------------------------------------------------------------------------------------------------------------------------

OrderedCaloHitList::~OrderedCaloHitList()
{
    for (const value_type &entry : m_theList)
        t_hitListPool.Release(entry.second);
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Add(const OrderedCaloHitList &rhs)
{
    if (rhs.m_theList.empty())
        return STATUS_CODE_SUCCESS;

    if (m_theList.empty())
    {
        m_theList.reserve(rhs.m_theList.size());
        for (const value_type &rhsEntry : rhs.m_theList)
        {
            const CaloHitList &src(*rhsEntry.second);
            CaloHitList *const pDst(t_hitListPool.Acquire(std::max<size_t>(4u, src.size())));
            pDst->assign(src.begin(), src.end());
            m_theList.emplace_back(rhsEntry.first, pDst);
        }
        return STATUS_CODE_SUCCESS;
    }

    // Two-pointer scan to count new layers and verify no duplicate hit exists in overlapping layers
    const size_t n1(m_theList.size());
    const size_t n2(rhs.m_theList.size());
    size_t i(0u), j(0u), nNewLayers(0u);
    bool hasDuplicate(false);

    while ((i < n1) && (j < n2))
    {
        const unsigned int l1(m_theList[i].first);
        const unsigned int l2(rhs.m_theList[j].first);
        if (l1 < l2)
        {
            ++i;
        }
        else if (l2 < l1)
        {
            ++nNewLayers;
            ++j;
        }
        else
        {
            const CaloHitList &dst(*m_theList[i].second);
            const CaloHitList &src(*rhs.m_theList[j].second);
            for (const CaloHit *const pCaloHit : src)
            {
                if (dst.end() != std::find(dst.begin(), dst.end(), pCaloHit))
                {
                    hasDuplicate = true;
                    break;
                }
            }
            if (hasDuplicate)
                break;
            ++i;
            ++j;
        }
    }
    if (!hasDuplicate && (j < n2))
        nNewLayers += (n2 - j);

    if (hasDuplicate)
    {
        for (const value_type &rhsEntry : rhs)
        {
            for (const CaloHit *const pCaloHit : *rhsEntry.second)
            {
                PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Add(pCaloHit, rhsEntry.first));
            }
        }
        return STATUS_CODE_SUCCESS;
    }

    if (0u == nNewLayers)
    {
        i = 0u;
        for (j = 0u; j < n2; ++j)
        {
            const unsigned int l2(rhs.m_theList[j].first);
            while (m_theList[i].first < l2)
                ++i;
            CaloHitList *const pDst(m_theList[i].second);
            const CaloHitList &src(*rhs.m_theList[j].second);
            pDst->insert(pDst->end(), src.begin(), src.end());
            ++i;
        }
        return STATUS_CODE_SUCCESS;
    }

    m_theList.resize(n1 + nNewLayers);
    int iBack(static_cast<int>(n1) - 1);
    int jBack(static_cast<int>(n2) - 1);
    int outBack(static_cast<int>(n1 + nNewLayers) - 1);

    while ((iBack >= 0) && (jBack >= 0))
    {
        const unsigned int l1(m_theList[static_cast<size_t>(iBack)].first);
        const unsigned int l2(rhs.m_theList[static_cast<size_t>(jBack)].first);
        if (l1 > l2)
        {
            m_theList[static_cast<size_t>(outBack--)] = m_theList[static_cast<size_t>(iBack--)];
        }
        else if (l2 > l1)
        {
            const CaloHitList &src(*rhs.m_theList[static_cast<size_t>(jBack--)].second);
            CaloHitList *const pDst(t_hitListPool.Acquire(std::max<size_t>(4u, src.size())));
            pDst->assign(src.begin(), src.end());
            m_theList[static_cast<size_t>(outBack--)] = value_type(l2, pDst);
        }
        else
        {
            CaloHitList *const pDst(m_theList[static_cast<size_t>(iBack--)].second);
            const CaloHitList &src(*rhs.m_theList[static_cast<size_t>(jBack--)].second);
            pDst->insert(pDst->end(), src.begin(), src.end());
            m_theList[static_cast<size_t>(outBack--)] = value_type(l1, pDst);
        }
    }

    while (jBack >= 0)
    {
        const unsigned int l2(rhs.m_theList[static_cast<size_t>(jBack)].first);
        const CaloHitList &src(*rhs.m_theList[static_cast<size_t>(jBack--)].second);
        CaloHitList *const pDst(t_hitListPool.Acquire(std::max<size_t>(4u, src.size())));
        pDst->assign(src.begin(), src.end());
        m_theList[static_cast<size_t>(outBack--)] = value_type(l2, pDst);
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Remove(const OrderedCaloHitList &rhs)
{
    for (const value_type &rhsEntry : rhs)
    {
        for (const CaloHit *const pCaloHit : *rhsEntry.second)
        {
            PANDORA_RETURN_RESULT_IF_AND_IF(STATUS_CODE_SUCCESS, STATUS_CODE_NOT_FOUND, !=, this->Remove(pCaloHit, rhsEntry.first));
        }
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Add(const CaloHitList &caloHitList)
{
    for (const CaloHit *const pCaloHit : caloHitList)
    {
        PANDORA_RETURN_RESULT_IF_AND_IF(STATUS_CODE_SUCCESS, STATUS_CODE_NOT_FOUND, !=, this->Add(pCaloHit, pCaloHit->GetPseudoLayer()));
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Remove(const CaloHitList &caloHitList)
{
    for (const CaloHit *const pCaloHit : caloHitList)
    {
        PANDORA_RETURN_RESULT_IF_AND_IF(STATUS_CODE_SUCCESS, STATUS_CODE_NOT_FOUND, !=, this->Remove(pCaloHit, pCaloHit->GetPseudoLayer()));
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::GetCaloHitsInPseudoLayer(const unsigned int pseudoLayer, CaloHitList *&pCaloHitList) const
{
    OrderedCaloHitList::const_iterator iter = this->find(pseudoLayer);

    if (this->end() == iter)
        return STATUS_CODE_NOT_FOUND;

    pCaloHitList = iter->second;

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

unsigned int OrderedCaloHitList::GetNCaloHitsInPseudoLayer(const unsigned int pseudoLayer) const
{
    OrderedCaloHitList::const_iterator iter = this->find(pseudoLayer);

    if (this->end() == iter)
        return 0;

    return iter->second->size();
}

//------------------------------------------------------------------------------------------------------------------------------------------

void OrderedCaloHitList::Reset()
{
    for (const value_type &entry : m_theList)
        t_hitListPool.Release(entry.second);

    this->clear();

    if (!this->empty())
        throw StatusCodeException(STATUS_CODE_FAILURE);
}

//------------------------------------------------------------------------------------------------------------------------------------------

void OrderedCaloHitList::FillCaloHitList(CaloHitList &caloHitList) const
{
    size_t totalHits(caloHitList.size());
    for (const value_type &entry : m_theList)
        totalHits += entry.second->size();

    if (caloHitList.capacity() < totalHits)
        caloHitList.reserve(totalHits);

    for (const value_type &entry : m_theList)
    {
        caloHitList.insert(caloHitList.end(), entry.second->begin(), entry.second->end());
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

bool OrderedCaloHitList::operator= (const OrderedCaloHitList &rhs)
{
    if (this == &rhs)
        return true;

    if (!this->empty())
        this->Reset();

    return (STATUS_CODE_SUCCESS == this->Add(rhs));
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Add(const CaloHit *const pCaloHit, const unsigned int pseudoLayer)
{
    if (m_theList.empty() || (m_theList.back().first < pseudoLayer))
    {
        if (m_theList.empty() && (m_theList.capacity() < 8u))
            m_theList.reserve(8u);
        CaloHitList *const pCaloHitList(t_hitListPool.Acquire());
        pCaloHitList->push_back(pCaloHit);
        m_theList.emplace_back(pseudoLayer, pCaloHitList);
        return STATUS_CODE_SUCCESS;
    }

    if (m_theList.back().first == pseudoLayer)
    {
        CaloHitList *const pCaloHitList(m_theList.back().second);
        if (pCaloHitList->end() != std::find(pCaloHitList->begin(), pCaloHitList->end(), pCaloHit))
            return STATUS_CODE_ALREADY_PRESENT;
        pCaloHitList->push_back(pCaloHit);
        return STATUS_CODE_SUCCESS;
    }

    TheList::iterator iter = std::lower_bound(m_theList.begin(), m_theList.end(), pseudoLayer,
        [](const value_type &lhs, const unsigned int rhs) -> bool { return (lhs.first < rhs); });

    if ((m_theList.end() == iter) || (iter->first != pseudoLayer))
    {
        CaloHitList *const pCaloHitList(t_hitListPool.Acquire());
        pCaloHitList->push_back(pCaloHit);
        m_theList.insert(iter, value_type(pseudoLayer, pCaloHitList));
    }
    else
    {
        if (iter->second->end() != std::find(iter->second->begin(), iter->second->end(), pCaloHit))
            return STATUS_CODE_ALREADY_PRESENT;

        iter->second->push_back(pCaloHit);
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode OrderedCaloHitList::Remove(const CaloHit *const pCaloHit, const unsigned int pseudoLayer)
{
    TheList::iterator listIter = std::lower_bound(m_theList.begin(), m_theList.end(), pseudoLayer,
        [](const value_type &lhs, const unsigned int rhs) -> bool { return (lhs.first < rhs); });

    if ((m_theList.end() == listIter) || (listIter->first != pseudoLayer))
        return STATUS_CODE_NOT_FOUND;

    CaloHitList::iterator caloHitIter = std::find(listIter->second->begin(), listIter->second->end(), pCaloHit);

    if (listIter->second->end() == caloHitIter)
        return STATUS_CODE_NOT_FOUND;

    caloHitIter = listIter->second->erase(caloHitIter);

    if (listIter->second->empty())
    {
        t_hitListPool.Release(listIter->second);
        listIter = m_theList.erase(listIter);
    }

    return STATUS_CODE_SUCCESS;
}

} // namespace pandora
