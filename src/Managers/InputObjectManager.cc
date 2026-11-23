/**
 *  @file   PandoraSDK/src/Managers/InputObjectManager.cc
 * 
 *  @brief  Implementation of the input object manager class.
 * 
 *  $Log: $
 */

#include "Managers/InputObjectManager.h"

#include "Objects/CaloHit.h"
#include "Objects/MCParticle.h"
#include "Objects/Track.h"

#include "Pandora/PandoraInternal.h"

#include <algorithm>
#include <unordered_set>

namespace pandora
{

namespace
{
template <typename U, typename Compare>
inline void SortManagedList(std::list<U> &list, Compare comp)
{
    list.sort(comp);
}

template <typename U, typename Compare>
inline void SortManagedList(std::vector<U> &vec, Compare comp)
{
    std::stable_sort(vec.begin(), vec.end(), comp);
}

template <typename U>
inline void ReserveManagedList(std::list<U> &, const size_t)
{
}

template <typename U>
inline void ReserveManagedList(std::vector<U> &vec, const size_t n)
{
    if (vec.capacity() < n)
        vec.reserve(n);
}

template <typename Container>
inline bool HasNoDuplicatesFast(const Container &c)
{
    const size_t n(c.size());
    if (n <= 1u)
        return true;

    thread_local std::vector<const void *> s_ptrs;
    s_ptrs.clear();
    if (s_ptrs.capacity() < n)
        s_ptrs.reserve(n);
    for (const auto *p : c)
        s_ptrs.push_back(static_cast<const void *>(p));

    if (n <= 32u)
    {
        const void *const *const d(s_ptrs.data());
        for (size_t i = 1u; i < n; ++i)
        {
            const void *const cur(d[i]);
            for (size_t j = 0u; j < i; ++j)
            {
                if (d[j] == cur)
                    return false;
            }
        }
        return true;
    }

    std::sort(s_ptrs.begin(), s_ptrs.end());
    return (s_ptrs.end() == std::adjacent_find(s_ptrs.begin(), s_ptrs.end()));
}
} // namespace

template<typename T>
InputObjectManager<T>::InputObjectManager(const Pandora *const pPandora) :
    Manager<T>(pPandora),
    m_inputListName("Input")
{
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
InputObjectManager<T>::~InputObjectManager()
{
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::CreateInputList()
{
    typename Manager<T>::NameToListMap::iterator existingListIter = Manager<T>::m_nameToListMap.find(m_inputListName);

    if (Manager<T>::m_nameToListMap.end() == existingListIter)
        return STATUS_CODE_FAILURE;

    // ATTN Defined ordering of input objects. After this, algorithms must control object sorting.
    SortManagedList(*existingListIter->second, PointerLessThan<T>());

    Manager<T>::m_currentListName = m_inputListName;
    Manager<T>::BumpStateEpoch();
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::CreateTemporaryListAndSetCurrent(const Algorithm *const pAlgorithm, const ObjectList &objectList,
    std::string &temporaryListName)
{
    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, Manager<T>::CreateTemporaryListAndSetCurrent(pAlgorithm, temporaryListName));
    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->AddObjectsToList(temporaryListName, objectList));

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::SaveList(const std::string &listName, const ObjectList &objectList)
{
    if (Manager<T>::m_nameToListMap.end() != Manager<T>::m_nameToListMap.find(listName))
        return this->AddObjectsToList(listName, objectList);

    ObjectList *const pObjectList(new ObjectList);

    if (!Manager<T>::m_nameToListMap.insert(typename Manager<T>::NameToListMap::value_type(listName, pObjectList)).second)
    {
        delete pObjectList;
        return STATUS_CODE_ALREADY_PRESENT;
    }

    *(Manager<T>::m_nameToListMap[listName]) = objectList;
    Manager<T>::m_savedLists.insert(listName);
    Manager<T>::BumpStateEpoch();

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::AddObjectsToList(const std::string &listName, const ObjectList &objectList)
{
    if (Manager<T>::m_nullListName == listName)
        return STATUS_CODE_NOT_ALLOWED;

    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(listName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_FOUND;

    ObjectList *const pSavedList = listIter->second;

    if (pSavedList == &objectList)
        return STATUS_CODE_INVALID_PARAMETER;

    if (objectList.empty())
        return STATUS_CODE_SUCCESS;

    if (pSavedList->empty() && HasNoDuplicatesFast(objectList))
    {
        *pSavedList = objectList;
        Manager<T>::BumpStateEpoch();
        return STATUS_CODE_SUCCESS;
    }

    ReserveManagedList(*pSavedList, pSavedList->size() + objectList.size());

    if ((pSavedList->size() + objectList.size()) <= 32u)
    {
        for (const T *const pT : objectList)
        {
            if (pSavedList->end() != std::find(pSavedList->begin(), pSavedList->end(), pT))
                return STATUS_CODE_ALREADY_PRESENT;

            pSavedList->push_back(pT);
        }
    }
    else
    {
        // ATTN For look-up efficiency
        std::unordered_set<const T*> savedSet(pSavedList->begin(), pSavedList->end());

        for (const T *const pT : objectList)
        {
            if (savedSet.count(pT))
                return STATUS_CODE_ALREADY_PRESENT;

            pSavedList->push_back(pT);
            (void) savedSet.insert(pT);
        }
    }

    Manager<T>::BumpStateEpoch();
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::RemoveObjectsFromList(const std::string &listName, const ObjectList &objectList)
{
    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(listName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_FOUND;

    ObjectList *const pSavedList = listIter->second;

    if (pSavedList == &objectList)
        return STATUS_CODE_INVALID_PARAMETER;

    bool anyRemoved(false);
    for (const T *const pT : objectList)
    {
        typename ObjectList::iterator savedObjectIter = std::find(pSavedList->begin(), pSavedList->end(), pT);

        if (pSavedList->end() != savedObjectIter)
        {
            savedObjectIter = pSavedList->erase(savedObjectIter);
            anyRemoved = true;
        }
    }

    if (anyRemoved)
        Manager<T>::BumpStateEpoch();

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::RenameList(const std::string &oldListName, const std::string &newListName)
{
    if (oldListName == m_inputListName)
        return STATUS_CODE_NOT_ALLOWED;

    return Manager<T>::RenameList(oldListName, newListName);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::EraseAllContent()
{
    typename Manager<T>::NameToListMap::const_iterator inputIter = Manager<T>::m_nameToListMap.find(m_inputListName);

    if (Manager<T>::m_nameToListMap.end() == inputIter)
    {
        std::cout << "InputObjectManager::EraseAllContent cannot retrieve object list " << std::endl;
    }
    else
    {
        for (const T *const pT : *inputIter->second)
            delete pT;
    }

    return Manager<T>::EraseAllContent();
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode InputObjectManager<T>::CreateInitialLists()
{
    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, Manager<T>::CreateInitialLists());
    Manager<T>::m_nameToListMap[m_inputListName] = new ObjectList;
    Manager<T>::m_savedLists.insert(m_inputListName);

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------------------------------

template class InputObjectManager<CaloHit>;
template class InputObjectManager<MCParticle>;
template class InputObjectManager<Track>;

} // namespace pandora
