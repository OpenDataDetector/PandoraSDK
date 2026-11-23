/**
 *  @file   PandoraSDK/src/Managers/Metadata.cc
 * 
 *  @brief  Implementation of metadata classes.
 * 
 *  $Log: $
 */

#include "Managers/Metadata.h"

#include "Pandora/PandoraInternal.h"

#include <algorithm>

namespace pandora
{

CaloHitMetadata::CaloHitMetadata(CaloHitList *const pCaloHitList, const std::string &caloHitListName, const bool initialHitAvailability) :
    m_pCaloHitList(pCaloHitList),
    m_caloHitListName(caloHitListName),
    m_usageMapSynced(false)
{
    m_flatEntries.reserve(pCaloHitList->size());
    const unsigned char initVal(initialHitAvailability ? 1u : 0u);

    for (const CaloHit *const pCaloHit : *pCaloHitList)
    {
        if ((pCaloHit->m_pMetaOwner == this) && (pCaloHit->m_metaSlot < m_flatEntries.size()) &&
            (m_flatEntries[pCaloHit->m_metaSlot].m_pCaloHit == pCaloHit))
        {
            throw StatusCodeException(STATUS_CODE_ALREADY_PRESENT);
        }

        const unsigned int slot(static_cast<unsigned int>(m_flatEntries.size()));
        pCaloHit->m_pMetaOwner = this;
        pCaloHit->m_metaSlot = slot;
        m_flatEntries.push_back(FlatHitUsage{pCaloHit, initVal});
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

CaloHitMetadata::~CaloHitMetadata()
{
    for (const FlatHitUsage &entry : m_flatEntries)
    {
        if (entry.m_pCaloHit && (entry.m_pCaloHit->m_pMetaOwner == this))
            entry.m_pCaloHit->m_pMetaOwner = nullptr;
    }

    for (const CaloHitReplacement *const pCaloHitReplacement : m_caloHitReplacementList)
    {
        for (const CaloHit *const pCaloHit : pCaloHitReplacement->m_newCaloHits)
            delete pCaloHit;

        delete pCaloHitReplacement;
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

void CaloHitMetadata::SyncUsageMap() const
{
    m_caloHitUsageMap.clear();
    m_caloHitUsageMap.reserve(m_flatEntries.size());
    for (const FlatHitUsage &entry : m_flatEntries)
    {
        if (entry.m_pCaloHit)
            m_caloHitUsageMap.emplace(entry.m_pCaloHit, entry.m_isAvailable != 0u);
    }
    m_usageMapSynced = true;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template <>
bool CaloHitMetadata::IsAvailable(const CaloHit *const pCaloHit) const
{
    if ((pCaloHit->m_pMetaOwner == this) && (pCaloHit->m_metaSlot < m_flatEntries.size()))
    {
        const FlatHitUsage &entry = m_flatEntries[pCaloHit->m_metaSlot];
        if (entry.m_pCaloHit == pCaloHit)
            return (entry.m_isAvailable != 0u);
    }

    const unsigned int nEntries(static_cast<unsigned int>(m_flatEntries.size()));
    for (unsigned int i = 0; i < nEntries; ++i)
    {
        if (m_flatEntries[i].m_pCaloHit == pCaloHit)
        {
            pCaloHit->m_pMetaOwner = this;
            pCaloHit->m_metaSlot = i;
            return (m_flatEntries[i].m_isAvailable != 0u);
        }
    }

    return false;
}

template <>
bool CaloHitMetadata::IsAvailable(const CaloHitList *const pCaloHitList) const
{
    for (const CaloHit *const pCaloHit : *pCaloHitList)
    {
        if (!this->IsAvailable(pCaloHit))
            return false;
    }

    return true;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template <>
StatusCode CaloHitMetadata::SetAvailability(const CaloHit *const pCaloHit, bool isAvailable)
{
    const unsigned char val(isAvailable ? 1u : 0u);

    if ((pCaloHit->m_pMetaOwner == this) && (pCaloHit->m_metaSlot < m_flatEntries.size()))
    {
        FlatHitUsage &entry = m_flatEntries[pCaloHit->m_metaSlot];
        if (entry.m_pCaloHit == pCaloHit)
        {
            entry.m_isAvailable = val;
            m_usageMapSynced = false;
            return STATUS_CODE_SUCCESS;
        }
    }

    const unsigned int nEntries(static_cast<unsigned int>(m_flatEntries.size()));
    for (unsigned int i = 0; i < nEntries; ++i)
    {
        if (m_flatEntries[i].m_pCaloHit == pCaloHit)
        {
            pCaloHit->m_pMetaOwner = this;
            pCaloHit->m_metaSlot = i;
            m_flatEntries[i].m_isAvailable = val;
            m_usageMapSynced = false;
            return STATUS_CODE_SUCCESS;
        }
    }

    return STATUS_CODE_NOT_FOUND;
}

template <>
StatusCode CaloHitMetadata::SetAvailability(const CaloHitList *const pCaloHitList, bool isAvailable)
{
    for (const CaloHit *const pCaloHit : *pCaloHitList)
    {
        PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->SetAvailability(pCaloHit, isAvailable));
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode CaloHitMetadata::Update(const CaloHitMetadata &caloHitMetadata)
{
    const CaloHitReplacementList &caloHitReplacementList(caloHitMetadata.GetCaloHitReplacementList());

    for (const CaloHitReplacement *const pCaloHitReplacement : caloHitReplacementList)
    {
        PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Update(*pCaloHitReplacement));
    }

    for (const FlatHitUsage &otherEntry : caloHitMetadata.m_flatEntries)
    {
        if (!otherEntry.m_pCaloHit)
            continue;

        if (STATUS_CODE_SUCCESS != this->SetAvailability(otherEntry.m_pCaloHit, otherEntry.m_isAvailable != 0u))
            return STATUS_CODE_FAILURE;
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode CaloHitMetadata::Update(const CaloHitReplacement &caloHitReplacement)
{
    for (const CaloHit *const pCaloHit : caloHitReplacement.m_newCaloHits)
    {
        if (m_pCaloHitList->end() != std::find(m_pCaloHitList->begin(), m_pCaloHitList->end(), pCaloHit))
            return STATUS_CODE_ALREADY_PRESENT;

        for (const FlatHitUsage &entry : m_flatEntries)
        {
            if (entry.m_pCaloHit == pCaloHit)
                return STATUS_CODE_ALREADY_PRESENT;
        }

        m_pCaloHitList->push_back(pCaloHit);
        const unsigned int slot(static_cast<unsigned int>(m_flatEntries.size()));
        pCaloHit->m_pMetaOwner = this;
        pCaloHit->m_metaSlot = slot;
        m_flatEntries.push_back(FlatHitUsage{pCaloHit, 1u});
    }

    if (m_pCaloHitList == &caloHitReplacement.m_oldCaloHits)
        return STATUS_CODE_FAILURE;

    for (const CaloHit *const pCaloHit : caloHitReplacement.m_oldCaloHits)
    {
        CaloHitList::iterator listIter = std::find(m_pCaloHitList->begin(), m_pCaloHitList->end(), pCaloHit);

        if (m_pCaloHitList->end() == listIter)
            return STATUS_CODE_FAILURE;

        listIter = m_pCaloHitList->erase(listIter);

        bool found(false);
        for (FlatHitUsage &entry : m_flatEntries)
        {
            if (entry.m_pCaloHit == pCaloHit)
            {
                if (pCaloHit->m_pMetaOwner == this)
                    pCaloHit->m_pMetaOwner = nullptr;
                entry.m_pCaloHit = nullptr;
                entry.m_isAvailable = 0u;
                found = true;
                break;
            }
        }

        if (!found)
            return STATUS_CODE_FAILURE;
    }

    m_usageMapSynced = false;
    m_caloHitReplacementList.push_back(new CaloHitReplacement(caloHitReplacement));

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

void CaloHitMetadata::Clear()
{
    for (const FlatHitUsage &entry : m_flatEntries)
    {
        if (entry.m_pCaloHit && (entry.m_pCaloHit->m_pMetaOwner == this))
            entry.m_pCaloHit->m_pMetaOwner = nullptr;
    }

    for (const CaloHitReplacement *const pCaloHitReplacement : m_caloHitReplacementList)
        delete pCaloHitReplacement;

    m_pCaloHitList = nullptr;
    m_caloHitListName.clear();
    m_flatEntries.clear();
    m_caloHitUsageMap.clear();
    m_usageMapSynced = true;
    m_caloHitReplacementList.clear();
}

//------------------------------------------------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------------------------------

ReclusterMetadata::ReclusterMetadata(CaloHitList *const pCaloHitList) :
    m_pCurrentCaloHitMetadata(nullptr),
    m_caloHitList(*pCaloHitList)
{
    if (m_caloHitList.empty())
        throw StatusCodeException(STATUS_CODE_NOT_INITIALIZED);
}

//------------------------------------------------------------------------------------------------------------------------------------------

ReclusterMetadata::~ReclusterMetadata()
{
    for (const NameToMetadataMap::value_type &mapEntry : m_nameToMetadataMap)
        delete mapEntry.second;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ReclusterMetadata::CreateCaloHitMetadata(CaloHitList *const pCaloHitList, const std::string &caloHitListName,
    const std::string &reclusterListName, const bool initialHitAvailability)
{
    m_pCurrentCaloHitMetadata = new CaloHitMetadata(pCaloHitList, caloHitListName, initialHitAvailability);

    if (!m_nameToMetadataMap.insert(NameToMetadataMap::value_type(reclusterListName, m_pCurrentCaloHitMetadata)).second)
    {
        delete m_pCurrentCaloHitMetadata;
        return STATUS_CODE_ALREADY_PRESENT;
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ReclusterMetadata::ExtractCaloHitMetadata(const std::string &reclusterListName, CaloHitMetadata *&pCaloHitMetaData)
{
    NameToMetadataMap::iterator iter = m_nameToMetadataMap.find(reclusterListName);

    if (m_nameToMetadataMap.end() == iter)
        return STATUS_CODE_FAILURE;

    pCaloHitMetaData = iter->second;
    iter = m_nameToMetadataMap.erase(iter);

    return STATUS_CODE_SUCCESS;
}

} // namespace pandora
